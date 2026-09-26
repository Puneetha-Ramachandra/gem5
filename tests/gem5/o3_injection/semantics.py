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

"""Checks the semantics of instructions injected into an O3 CPU with an
O3Injector: their results, that each commits exactly once even when the
pipeline squashes them, and that injecting many at once only applies back
pressure. Exits with a non-zero status if a check fails."""

import argparse
import sys

import o3_system
from o3_system import (
    REGS,
    SCRATCH_BASE,
)

import m5
from m5.objects import *

MASK = (1 << 64) - 1

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--isa", choices=o3_system.ISAS, default="riscv")
args = parser.parse_args()

system = o3_system.build(
    args.isa,
    exclusive=True,
    # Small queues, so that the checks below also cover the pipeline
    # stalling on them.
    cpu_params=dict(LQEntries=8, SQEntries=8, numROBEntries=32),
)
root = Root(full_system=False, system=system)
m5.instantiate()

inj = system.injector
inj.mapMemory(SCRATCH_BASE, 0x10000)

failures = 0


def check(name, got, expected):
    global failures
    if got == expected:
        print(f"PASS {name}")
    else:
        print(f"FAIL {name}: got {got:#x}, expected {expected:#x}")
        failures += 1


def run():
    """Simulate until all the injected instructions are done."""
    cause = m5.simulate(10**10).getCause()
    if cause != "injected instructions done" or inj.outstanding() != 0:
        print(
            f"FAIL simulation stopped with '{cause}' and "
            f"{inj.outstanding()} instructions outstanding"
        )
        sys.exit(1)


# Integer operations, with the reference semantics documented in
# O3Injector.py.
def reference(func, a, b):
    return {
        "add": lambda: (a + b) & MASK,
        "sub": lambda: (a - b) & MASK,
        "mul": lambda: (a * b) & MASK,
        "div": lambda: a // b if b else MASK,
        "rem": lambda: a % b if b else a,
        "and": lambda: a & b,
        "or": lambda: a | b,
        "xor": lambda: a ^ b,
        "sll": lambda: (a << (b & 63)) & MASK,
        "srl": lambda: a >> (b & 63),
    }[func]()


operands = (
    (0x0123456789ABCDEF, 0x0000000000000013),
    (0xFFFFFFFFFFFFFFFF, 0x0000000000000002),
    (0x8000000000000000, 0x0000000000000000),
    (0x00000000DEADBEEF, 0xFFFFFFFFFFFFFFC1),
)
funcs = ("add", "sub", "mul", "div", "rem", "and", "or", "xor", "sll", "srl")
a_reg, b_reg = REGS[0], REGS[1]
for a, b in operands:
    inj.loadImm(a_reg, a)
    inj.loadImm(b_reg, b)
    for i, func in enumerate(funcs):
        inj.intOp(func, REGS[2 + i], a_reg, b_reg)
    run()
    for i, func in enumerate(funcs):
        check(
            f"{func}({a:#x}, {b:#x})",
            inj.readReg(REGS[2 + i]),
            reference(func, a, b),
        )

# A dependent chain, which has to wait for each result.
inj.loadImm(a_reg, 3)
inj.loadImm(b_reg, 5)
for _ in range(20):
    inj.intOp("mul", a_reg, a_reg, b_reg)
run()
check("dependent chain", inj.readReg(a_reg), (3 * 5**20) & MASK)

# Loads and stores of every size, overlapping each other. Many of the loads
# get their data forwarded from stores still in the store queue.
base, data = REGS[0], REGS[1]
inj.loadImm(base, SCRATCH_BASE)
inj.loadImm(data, 0x1122334455667788)
inj.store(data, base, 0, 8)
inj.loadImm(data, 0xAA)
inj.store(data, base, 3, 1)
inj.loadImm(data, 0xBBCC)
inj.store(data, base, 6, 2)
inj.load(REGS[2], base, 0, 8)
inj.load(REGS[3], base, 2, 4)
inj.load(REGS[4], base, 6, 2)
inj.load(REGS[5], base, 7, 1)
run()
memory = bytearray((0x1122334455667788).to_bytes(8, "little"))
memory[3:4] = (0xAA).to_bytes(1, "little")
memory[6:8] = (0xBBCC).to_bytes(2, "little")
memory = int.from_bytes(memory, "little")
check("load 8 after overlapping stores", inj.readReg(REGS[2]), memory)
check("load 4 at offset 2", inj.readReg(REGS[3]), (memory >> 16) & 0xFFFFFFFF)
check("load 2 at offset 6", inj.readReg(REGS[4]), 0xBBCC)
check("load 1 at offset 7", inj.readReg(REGS[5]), 0xBB)
check("memory after stores", inj.readMem(SCRATCH_BASE, 8), memory)

# Instructions that make the pipeline squash or serialize. The injected
# instructions squashed with the rest are fetched again and still commit
# exactly once, so the count ends at 100.
counter, one = REGS[0], REGS[1]
inj.loadImm(counter, 0)
inj.loadImm(one, 1)
for i in range(100):
    inj.intOp("add", counter, counter, one)
    [inj.flush, inj.serialize, inj.fence, inj.nop][i % 4]()
run()
check("count across flushes", inj.readReg(counter), 100)

# Many more instructions than fit in the pipeline at once.
base, one, counter, loaded = REGS[0:4]
inj.loadImm(base, SCRATCH_BASE)
inj.loadImm(one, 1)
inj.loadImm(counter, 0)
for i in range(2000):
    inj.store(counter, base, 8 * (i % 64), 8)
    inj.intOp("add", counter, counter, one)
    inj.load(loaded, base, 8 * (i % 64), 8)
run()
check("count after 6000 instructions", inj.readReg(counter), 2000)
check("last value loaded", inj.readReg(loaded), 1999)
check("last value stored", inj.readMem(SCRATCH_BASE + 8 * (1999 % 64)), 1999)

if failures:
    print(f"{failures} checks failed")
    sys.exit(1)
print("All checks passed")
