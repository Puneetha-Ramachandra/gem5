/*
 * Copyright 2026 Google LLC
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met: redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer;
 * redistributions in binary form must reproduce the above copyright
 * notice, this list of conditions and the following disclaimer in the
 * documentation and/or other materials provided with the distribution;
 * neither the name of the copyright holders nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "cpu/o3/inst_injector.hh"

#include "base/logging.hh"
#include "base/trace.hh"
#include "cpu/o3/cpu.hh"
#include "cpu/o3/dyn_inst.hh"
#include "debug/O3Inject.hh"

namespace gem5
{

namespace o3
{

InstInjector::InstInjector(CPU *_cpu) : cpu(_cpu), stats(_cpu)
{
    exclusive.fill(false);
    nextPC.fill(0x1000);
}

void
InstInjector::inject(ThreadID tid, const StaticInstPtr &inst)
{
    inject(tid, inst, nextPC[tid]);
    nextPC[tid] += 4;
}

void
InstInjector::inject(ThreadID tid, const StaticInstPtr &inst, Addr pc)
{
    fatal_if(tid >= cpu->numThreads,
             "Cannot inject into thread %d, %s has %d threads.", tid,
             cpu->name(), cpu->numThreads);
    fatal_if(inst->isControl(), "Cannot inject control instruction %s.",
             inst->disassemble(pc));
    fatal_if(inst->isMacroop(),
             "Cannot inject macro-op %s, inject its micro-ops instead.",
             inst->disassemble(pc));
    fatal_if(cpu->checker,
             "Instruction injection is not supported with a checker CPU.");

    DPRINTF(O3Inject, "[tid:%i] Queueing %s.\n", tid, inst->disassemble(pc));
    queue[tid].push(Entry{inst, pc});
    stats.injected++;

    // The CPU may have gone to sleep with nothing left to do.
    if (!cpu->switchedOut()) {
        cpu->wakeCPU();
    }
}

void
InstInjector::setExclusive(ThreadID tid, bool is_exclusive)
{
    DPRINTF(O3Inject, "[tid:%i] %s exclusive mode.\n", tid,
            is_exclusive ? "Entering" : "Leaving");
    const bool was_exclusive = exclusive[tid];
    exclusive[tid] = is_exclusive;

    // Fetch has been following the PCs of the injected instructions.
    // Squashing makes it restart from the thread's PC.
    if (was_exclusive && !is_exclusive && !cpu->switchedOut()) {
        cpu->squashFromTC(tid);
    }
}

bool
InstInjector::done() const
{
    for (ThreadID tid = 0; tid < cpu->numThreads; tid++) {
        if (numOutstanding(tid)) {
            return false;
        }
    }
    return cpu->iew.ldstQueue.sqEmpty();
}

void
InstInjector::fetched(const DynInstPtr &inst)
{
    DPRINTF(O3Inject, "[tid:%i] [sn:%llu] Fetched %s.\n", inst->threadNumber,
            inst->seqNum,
            inst->staticInst->disassemble(inst->pcState().instAddr()));
    queue[inst->threadNumber].fetched(inst->seqNum);
    stats.fetched++;
}

void
InstInjector::squash(ThreadID tid, InstSeqNum seq_num)
{
    unsigned count = queue[tid].squash(seq_num);
    if (count) {
        DPRINTF(O3Inject,
                "[tid:%i] Squash after [sn:%llu] removed %d injected "
                "instructions, fetching them again.\n",
                tid, seq_num, count);
        stats.squashed += count;
    }
}

void
InstInjector::committed(const DynInstPtr &inst)
{
    DPRINTF(O3Inject, "[tid:%i] [sn:%llu] Committed %s.\n", inst->threadNumber,
            inst->seqNum,
            inst->staticInst->disassemble(inst->pcState().instAddr()));
    queue[inst->threadNumber].committed(inst->seqNum);
    stats.committed++;
}

InstInjector::InjectorStats::InjectorStats(CPU *cpu)
    : statistics::Group(cpu, "injector"),
      ADD_STAT(injected, statistics::units::Count::get(),
               "Number of instructions injected"),
      ADD_STAT(fetched, statistics::units::Count::get(),
               "Number of times an injected instruction was fetched"),
      ADD_STAT(squashed, statistics::units::Count::get(),
               "Number of times an injected instruction was squashed and had "
               "to be fetched again"),
      ADD_STAT(committed, statistics::units::Count::get(),
               "Number of injected instructions committed")
{
    injected.flags(statistics::nozero);
    fetched.flags(statistics::nozero);
    squashed.flags(statistics::nozero);
    committed.flags(statistics::nozero);
}

} // namespace o3
} // namespace gem5
