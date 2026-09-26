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

"""A small SE mode system with one O3 CPU and an O3Injector, shared by the
O3 injection tests."""

import m5
from m5.objects import *

from gem5.resources.resource import obtain_resource

ISAS = ("riscv", "x86", "arm")

_cpu_classes = {
    "riscv": "RiscvO3CPU",
    "x86": "X86O3CPU",
    "arm": "ArmO3CPU",
}

# Any program works: exclusive threads never execute it.
_binaries = {
    "riscv": "riscv-hello",
    "x86": "x86-hello64-static",
    "arm": "arm-hello64-static",
}

# Integer registers the tests use. Their indices mean the same thing in the
# integer register class of every supported ISA.
REGS = tuple(range(1, 16))

# Where the tests map memory for injected loads and stores.
SCRATCH_BASE = 0x40000000

# The CPU runs at 1GHz, and a tick is a picosecond.
CYCLE_TICKS = 1000


def _cache(**params):
    defaults = dict(
        size="16KiB",
        assoc=4,
        tag_latency=2,
        data_latency=2,
        response_latency=2,
        mshrs=8,
        tgts_per_mshr=8,
    )
    defaults.update(params)
    return Cache(**defaults)


def build(
    isa,
    exclusive=True,
    check=False,
    injector_params=None,
    cpu_params=None,
    dcache_params=None,
    binary=None,
    output=None,
):
    """Build the system and return it. The O3Injector is system.injector.

    injector_params, cpu_params and dcache_params override parameters of
    the O3Injector, the O3 CPU and its data cache. output is where the
    program's stdout goes.
    """
    system = System()
    system.clk_domain = SrcClockDomain(
        clock="1GHz", voltage_domain=VoltageDomain()
    )
    system.mem_mode = "timing"
    system.mem_ranges = [AddrRange("512MiB")]

    system.cpu = getattr(m5.objects, _cpu_classes[isa])(**(cpu_params or {}))
    system.cpu.createInterruptController()
    system.cpu.icache = _cache()
    system.cpu.dcache = _cache(**(dcache_params or {}))

    system.membus = SystemXBar()
    system.cpu.icache.cpu_side = system.cpu.icache_port
    system.cpu.icache.mem_side = system.membus.cpu_side_ports
    system.cpu.dcache.cpu_side = system.cpu.dcache_port
    system.cpu.dcache.mem_side = system.membus.cpu_side_ports
    if isa == "x86":
        system.cpu.interrupts[0].pio = system.membus.mem_side_ports
        system.cpu.interrupts[0].int_requestor = system.membus.cpu_side_ports
        system.cpu.interrupts[0].int_responder = system.membus.mem_side_ports

    system.physmem = SimpleMemory(range=system.mem_ranges[0], latency="30ns")
    system.physmem.port = system.membus.mem_side_ports
    system.system_port = system.membus.cpu_side_ports

    if binary is None:
        binary = obtain_resource(_binaries[isa]).get_local_path()
    system.workload = SEWorkload.init_compatible(binary)
    process = Process(executable=binary, cmd=[binary])
    if output is not None:
        process.output = output
    system.cpu.workload = process
    system.cpu.createThreads()

    system.injector = O3Injector(
        cpu=system.cpu,
        exclusive=exclusive,
        check=check,
        **(injector_params or {}),
    )
    return system
