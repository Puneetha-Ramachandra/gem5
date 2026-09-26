# Copyright 2026 Google LLC
# All rights reserved.
#
# Redistribution and use in source and binary forms, with or without
# modification, are permitted provided that the following conditions are
# met: redistributions of source code must retain the above copyright
# notice, this list of conditions and the following disclaimer;
# redistributions in binary form must reproduce the above copyright
# notice, this list of conditions and the following disclaimer in the
# documentation and/or other materials provided with the distribution;
# neither the name of the copyright holders nor the names of its
# contributors may be used to endorse or promote products derived from
# this software without specific prior written permission.
#
# THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
# "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
# LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
# A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
# OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
# SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
# LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
# DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
# THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
# (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
# OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

"""Fuzzes the backend of the O3 CPU.

Runs random programs of synthetic instructions on an O3 CPU that executes
nothing else, and checks every instruction that commits against a
reference model (O3Injector's check parameter), then the memory the
programs wrote. The programs are built to stress the parts of the backend
where ordering matters:

- loads and stores of 1 to 8 bytes to a few hot addresses, through base
  registers that alias each other, misaligned and crossing cache lines
  and pages, so that loads get forwarded from stores, partially overlap
  them, or have to be replayed after a memory order violation;
- store addresses and data that depend on long latency divisions, so
  that younger loads run ahead of them;
- instructions that squash the pipeline or serialize it, and squashes of
  the whole pipeline at random times.

A program that doesn't finish in time is reported as a deadlock. Exits
with a non-zero status on the first failure, after printing how to
reproduce it and saving the failing program. The run is deterministic for
a given ISA, profile and seed.
"""

import argparse
import json
import os
import random
import sys

import o3_system
from o3_system import (
    REGS,
    SCRATCH_BASE,
)

import m5
from m5.objects import *


def profile_params(name):
    """O3 CPU and data cache parameters of each profile."""
    narrow = {
        f"{stage}Width": 2
        for stage in (
            "fetch",
            "decode",
            "rename",
            "dispatch",
            "issue",
            "wb",
            "commit",
            "squash",
        )
    }
    return {
        # gem5's defaults.
        "default": ({}, {}),
        # Everything tiny, so that every queue and buffer fills up, and a
        # small data cache that keeps missing.
        "small": (
            dict(
                narrow,
                numROBEntries=24,
                LQEntries=4,
                SQEntries=4,
                instQueues=[IQUnit(numEntries=8)],
                store_set_clear_period=100,
            ),
            dict(size="1KiB", assoc=2, mshrs=2, tgts_per_mshr=2),
        ),
        # Two instruction queues.
        "split_iq": (
            dict(
                instQueues=[IQUnit(numEntries=16), IQUnit(numEntries=16)],
                iqInsertionPolicy="LeastLoaded",
            ),
            {},
        ),
        # One cache port each for loads and stores, so that loads which
        # cross cache lines take several cycles to send.
        "ports": (dict(cacheLoadPorts=1, cacheStorePorts=1), {}),
    }[name]


PROFILES = ("default", "small", "split_iq", "ports")


# The memory the programs use: three pages.
PAGE = 0x1000
SCRATCH_SIZE = 3 * PAGE


class ProgramGenerator:
    """Generates random programs of synthetic instructions.

    Instructions are tuples of an O3Injector method name and its
    arguments, e.g., ("load", 5, 1, 8, 4).
    """

    FUNCS = ("add", "sub", "and", "or", "xor", "sll", "srl")
    SIZES = (1, 2, 4, 8)

    def __init__(self, rng):
        self.rng = rng
        # Registers holding the base addresses, the constants they are
        # computed from, a zero that takes long to compute, 1, a big number,
        # and data.
        self.bases = REGS[0:3]
        self.base_values = (
            # Aligned, near the end of a cache line.
            SCRATCH_BASE + 0x40,
            # Misaligned, aliasing the first one.
            SCRATCH_BASE + 0x45,
            # Near a page boundary.
            SCRATCH_BASE + PAGE - 0x10,
        )
        self.consts = REGS[3:6]
        self.zero = REGS[6]
        self.one = REGS[7]
        self.big = REGS[8]
        self.data = REGS[9:15]

    def prologue(self):
        prog = [
            ("loadImm", self.zero, 0),
            ("loadImm", self.one, 1),
            ("loadImm", self.big, 1000),
        ]
        for const, value in zip(self.consts, self.base_values):
            prog.append(("loadImm", const, value))
        for base, const in zip(self.bases, self.consts):
            prog.append(("intOp", "add", base, const, self.zero))
        for reg in self.data:
            prog.append(("loadImm", reg, self.value()))
        return prog

    def value(self):
        rng = self.rng
        return rng.choice(
            (
                rng.getrandbits(64),
                rng.getrandbits(8),
                (1 << 64) - 1 - rng.getrandbits(4),
                0,
            )
        )

    def mem_operands(self):
        rng = self.rng
        size = rng.choice(self.SIZES)
        # Offsets around the base, crossing cache lines and pages.
        offset = rng.randint(-24, 24)
        return rng.choice(self.bases), offset, size

    def instruction(self):
        rng = self.rng
        kind = rng.choices(
            (
                "alu",
                "mul",
                "div",
                "li",
                "load",
                "store",
                "slow_base",
                "slow_data",
                "marker",
            ),
            weights=(30, 6, 4, 6, 22, 20, 4, 4, 4),
        )[0]
        d = lambda: rng.choice(self.data)
        if kind == "alu":
            return ("intOp", rng.choice(self.FUNCS), d(), d(), d())
        if kind == "mul":
            return ("intOp", "mul", d(), d(), d())
        if kind == "div":
            return ("intOp", rng.choice(("div", "rem")), d(), d(), d())
        if kind == "li":
            return ("loadImm", d(), self.value())
        if kind == "load":
            base, offset, size = self.mem_operands()
            return ("load", d(), base, offset, size)
        if kind == "store":
            base, offset, size = self.mem_operands()
            return ("store", d(), base, offset, size)
        if kind == "slow_base":
            # Recompute a base register from 1 / 1000 = 0, so that its
            # value is only known after a division.
            i = rng.randrange(len(self.bases))
            return [
                ("intOp", "div", self.zero, self.one, self.big),
                ("intOp", "add", self.bases[i], self.consts[i], self.zero),
            ]
        if kind == "slow_data":
            # Store data from a division.
            base, offset, size = self.mem_operands()
            reg = d()
            return [
                ("intOp", "div", reg, d(), d()),
                ("store", reg, base, offset, size),
            ]
        return (rng.choice(("flush", "serialize", "fence", "nop")),)

    def program(self, length):
        prog = self.prologue()
        while len(prog) < length:
            inst = self.instruction()
            if isinstance(inst, list):
                prog.extend(inst)
            else:
                prog.append(inst)
        return prog


parser = argparse.ArgumentParser(
    description=__doc__, formatter_class=argparse.RawTextHelpFormatter
)
parser.add_argument("--isa", choices=o3_system.ISAS, default="riscv")
parser.add_argument("--profile", choices=PROFILES, default="default")
parser.add_argument("--seed", type=int, default=0)
parser.add_argument(
    "--programs", type=int, default=10, help="number of programs to run"
)
parser.add_argument(
    "--length", type=int, default=400, help="instructions per program"
)
parser.add_argument(
    "--squash-interval",
    type=int,
    default=50,
    help="squash the whole pipeline at random, on average every this many "
    "cycles (0 never)",
)
parser.add_argument(
    "--replay", help="run the program saved in this file instead"
)
args = parser.parse_args()

cpu_params, dcache_params = profile_params(args.profile)
system = o3_system.build(
    args.isa,
    exclusive=True,
    check=True,
    injector_params=dict(squash_interval=args.squash_interval, seed=args.seed),
    cpu_params=cpu_params,
    dcache_params=dcache_params,
)
root = Root(full_system=False, system=system)
m5.instantiate()

inj = system.injector
# Two pages around the scratch memory are left unmapped, so a program that
# goes out of bounds faults instead of silently passing.
inj.mapMemory(SCRATCH_BASE, SCRATCH_SIZE)


def save(prog, name):
    path = os.path.join(m5.options.outdir, name)
    with open(path, "w") as f:
        json.dump(prog, f)
    return path


def fail(message, prog):
    path = save(prog, "failing_program.json")
    print(f"FAIL {message}")
    print(
        f"Reproduce with --isa {args.isa} --profile {args.profile} "
        f"--seed {args.seed}, or run the failing program alone with "
        f"--replay {path}"
    )
    sys.exit(1)


if args.replay:
    with open(args.replay) as f:
        programs = [json.load(f)]
else:
    gen = ProgramGenerator(random.Random(args.seed))
    programs = (gen.program(args.length) for _ in range(args.programs))

total = 0
for n, prog in enumerate(programs):
    # If the simulator crashes, this is the program that crashed it.
    save(prog, "current_program.json")
    for inst in prog:
        getattr(inj, inst[0])(*inst[1:])
    # No instruction takes more than a few hundred cycles.
    cause = m5.simulate(len(prog) * 1000 * 1000).getCause()
    if cause == "injection check failed":
        fail(f"program {n}: an instruction did the wrong thing", prog)
    if cause != "injected instructions done":
        fail(
            f"program {n}: stopped with '{cause}' and "
            f"{inj.outstanding()} instructions not committed, the "
            f"pipeline is probably stuck",
            prog,
        )
    total += len(prog)

bad_bytes = inj.checkMemory()
if bad_bytes:
    fail(f"{bad_bytes} bytes of memory are wrong", [])

print(f"PASS {total} instructions checked")
