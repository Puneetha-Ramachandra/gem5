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

"""Checks that the O3 CPU's timing matches its functional unit
configuration.

For each class of instructions the function units execute, except memory
accesses, injects a chain of dependent instructions and a stream of
independent ones of that class, and measures the cycles per instruction. A dependent chain should take the unit's latency per
instruction; an independent stream should be limited by the number of
units, whether they are pipelined, and the issue width. The difference
between two lengths of each pattern cancels the time it takes to fill and
drain the pipeline. Exits with a non-zero status if a measurement is off by
more than the tolerance."""

import argparse
import sys

import o3_system
from o3_system import REGS

import m5
from m5.objects import *

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--isa", choices=o3_system.ISAS, default="riscv")
parser.add_argument(
    "--tolerance",
    type=float,
    default=0.05,
    help="relative error allowed, in cycles per instruction",
)
args = parser.parse_args()

system = o3_system.build(args.isa, exclusive=True)
root = Root(full_system=False, system=system)

# What the configuration says.
cpu = system.cpu
units = {}
for fu in cpu.instQueues[0].fuPool.FUList:
    for op in fu.opList:
        units.setdefault(
            str(op.opClass), (int(fu.count), int(op.opLat), op.pipelined)
        )

m5.instantiate()
inj = system.injector


def cycles(inject, n):
    """The cycles it takes to run n instructions injected by inject."""
    start = m5.curTick()
    inject(n)
    cause = m5.simulate().getCause()
    assert cause == "injected instructions done", cause
    return (m5.curTick() - start) / o3_system.CYCLE_TICKS


def per_instruction(inject, n=200):
    return (cycles(inject, 2 * n) - cycles(inject, n)) / n


a, b = REGS[0], REGS[1]
inj.loadImm(a, 7)
inj.loadImm(b, 3)
m5.simulate()

failures = 0


def check(name, measured, expected):
    global failures
    ok = abs(measured - expected) <= max(args.tolerance * expected, 0.02)
    print(
        f"{'PASS' if ok else 'FAIL'} {name}: {measured:.2f} cycles per "
        f"instruction, expected {expected:.2f}"
    )
    failures += not ok


issue_width = int(cpu.issueWidth)
for op_class, (count, latency, pipelined) in sorted(units.items()):
    # Memory accesses have their own timing.
    if "Mem" in op_class or "Load" in op_class or "Store" in op_class:
        continue

    # Additions executed on a unit of this class.
    def chain(n):
        for _ in range(n):
            inj.intOpClass("add", a, a, b, op_class)

    def stream(n):
        for i in range(n):
            inj.intOpClass("add", REGS[2 + i % 12], a, b, op_class)

    check(f"{op_class} latency", per_instruction(chain), latency)
    # A pipelined unit starts an instruction every cycle, one that isn't
    # starts one per latency.
    per_unit = 1 if pipelined else latency
    check(
        f"{op_class} throughput",
        per_instruction(stream),
        max(per_unit / count, 1 / issue_width),
    )

if failures:
    print(f"{failures} checks failed")
    sys.exit(1)
print("All checks passed")
