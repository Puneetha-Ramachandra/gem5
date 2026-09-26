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

from m5.objects.Probe import ProbeListenerObject
from m5.params import *
from m5.proxy import *
from m5.SimObject import cxxMethod


class O3Injector(ProbeListenerObject):
    """Injects ISA independent synthetic instructions into an O3 CPU.

    The instructions use the integer registers of the CPU's ISA, named by
    their index in its integer register class, and treat every value as a
    64 bit unsigned integer. Loads and stores are little endian, access 1,
    2, 4 or 8 bytes at base + offset, and loads zero extend.

    Injected instructions enter the pipeline at fetch, commit exactly once
    and in order, and never change the architectural PC, see
    src/cpu/o3/inst_injector.hh. Call the methods below after
    m5.instantiate(), then simulate.
    """

    type = "O3Injector"
    cxx_class = "gem5::o3::Injector"
    cxx_header = "cpu/o3/inject/injector.hh"

    cpu = Param.BaseO3CPU("The CPU to inject instructions into")
    manager = Self.cpu

    exclusive = Param.Bool(
        False,
        "Make the CPU's threads execute only injected instructions and "
        "never fetch from memory",
    )
    check = Param.Bool(
        False,
        "Check every injected instruction that commits against a reference "
        "model, and exit the simulation loop with 'injection check failed' "
        "at the first difference. Needs exclusive=True",
    )
    squash_interval = Param.Cycles(
        0,
        "If not 0, squash every instruction in the pipeline at random "
        "times, on average every squash_interval cycles, while injected "
        "instructions haven't committed. The injected instructions are "
        "fetched again, so this exercises squash recovery without changing "
        "what the program computes",
    )
    seed = Param.UInt64(0, "Seed of the random squashes")
    exit_when_done = Param.Bool(
        True,
        "Exit the simulation loop once every injected instruction has "
        "committed and the store queue is empty",
    )

    def intOp(self, func, dest, src1, src2, tid=0):
        """dest = func(src1, src2)

        func is one of add, sub, mul, div, rem, and, or, xor, sll and srl.
        Division is unsigned and gives all ones when dividing by 0; the
        remainder of a division by 0 is the dividend. Shifts use the low 6
        bits of src2.
        """
        self.intOpClass(func, dest, src1, src2, "", tid)

    @cxxMethod(cxx_name="intOp")
    def intOpClass(self, func, dest, src1, src2, op_class, tid=0):
        """Like intOp, but executes on a function unit for op_class, e.g.,
        "FloatAdd", instead of the one matching func."""
        pass

    @cxxMethod
    def loadImm(self, dest, imm, tid=0):
        """dest = imm"""
        pass

    @cxxMethod
    def load(self, dest, base, offset=0, size=8, tid=0):
        """dest = memory[base + offset], zero extended"""
        pass

    @cxxMethod
    def store(self, src, base, offset=0, size=8, tid=0):
        """memory[base + offset] = src"""
        pass

    @cxxMethod
    def nop(self, tid=0):
        """An instruction that does nothing."""
        pass

    @cxxMethod
    def fence(self, tid=0):
        """A full memory barrier."""
        pass

    @cxxMethod
    def flush(self, tid=0):
        """Squashes all younger instructions when it commits. The injected
        ones among them are fetched again."""
        pass

    @cxxMethod
    def serialize(self, tid=0):
        """Executes non-speculatively and serializes the instructions after
        it."""
        pass

    @cxxMethod
    def setPC(self, pc, tid=0):
        """With exclusive=True, give the next injected instruction this PC,
        and the ones after it consecutive PCs. Injecting the same sequence
        again from the same PC looks like a loop to PC-indexed predictors.
        """
        pass

    @cxxMethod
    def mapMemory(self, vaddr, size, tid=0):
        """Map [vaddr, vaddr + size) in the address space of the thread's
        process (SE mode only), for injected loads and stores to use."""
        pass

    @cxxMethod
    def outstanding(self, tid=0):
        """The number of injected instructions that haven't committed."""
        pass

    @cxxMethod
    def readReg(self, idx, tid=0):
        """The architectural value of integer register idx."""
        pass

    @cxxMethod
    def readMem(self, vaddr, size=8, tid=0):
        """The little endian value of size bytes at vaddr, read
        functionally."""
        pass

    @cxxMethod
    def checkMemory(self, tid=0):
        """With check=True, once the injected instructions are done,
        compare the memory their stores wrote with the reference model.
        Returns the number of bytes that differ."""
        pass

    @cxxMethod
    def checkFailures(self):
        """With check=True, the number of injected instructions that did
        something else than the reference model."""
        pass
