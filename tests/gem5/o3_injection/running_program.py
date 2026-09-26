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

"""Injects instructions into a program while it runs on an O3 CPU, at many
points of its execution, and checks that the program still runs correctly:
injected instructions must not change the architectural PC, even when the
pipeline squashes them or they make it squash. Exits with a non-zero status
if a check fails."""

import argparse
import os
import random
import sys

import o3_system

import m5
from m5.objects import *

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--isa", choices=o3_system.ISAS, default="riscv")
parser.add_argument("--seed", type=int, default=1)
args = parser.parse_args()

output = os.path.join(m5.options.outdir, "program.out")
system = o3_system.build(args.isa, exclusive=False, output=output)
root = Root(full_system=False, system=system)
m5.instantiate()

inj = system.injector
rng = random.Random(args.seed)
program_exit = "exiting with last active thread context"

# Alternate between letting the program run for a while and injecting a
# few instructions that don't change registers or memory, but make the
# pipeline squash or serialize around them.
markers = (inj.nop, inj.fence, inj.flush, inj.serialize)
batches = 0
cause = None
while True:
    cause = m5.simulate(rng.randint(1, 500) * 1000).getCause()
    if cause == program_exit:
        break
    for _ in range(rng.randint(1, 8)):
        rng.choice(markers)()
    batches += 1
    cause = m5.simulate().getCause()
    if cause == program_exit:
        break
    if cause != "injected instructions done":
        print(f"FAIL simulation stopped with '{cause}'")
        sys.exit(1)

with open(output) as f:
    printed = f.read()
print(f"The program exited after {batches} injections and printed:")
print(printed)
if "Hello world!" not in printed:
    print("FAIL the program didn't print what it should")
    sys.exit(1)
if batches < 10:
    print("FAIL the program exited before enough injections")
    sys.exit(1)
print("All checks passed")
