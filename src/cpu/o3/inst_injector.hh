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

#ifndef __CPU_O3_INST_INJECTOR_HH__
#define __CPU_O3_INST_INJECTOR_HH__

#include <array>

#include "base/statistics.hh"
#include "base/types.hh"
#include "cpu/inst_seq.hh"
#include "cpu/o3/dyn_inst_ptr.hh"
#include "cpu/o3/inject_queue.hh"
#include "cpu/o3/limits.hh"
#include "cpu/static_inst_fwd.hh"

namespace gem5
{

namespace o3
{

class CPU;

/**
 * Inserts instructions supplied from outside the program, e.g., from a
 * Python script or a tester, into the instruction stream of an O3 thread.
 *
 * Injected instructions enter the pipeline at fetch, between two
 * instructions, and ahead of any instruction fetched after them. They get
 * their sequence numbers from the normal allocator and go through decode,
 * rename, issue and commit like fetched instructions, so they are subject
 * to the same ordering rules and back pressure.
 *
 * Injected instructions never change the architectural PC. Each one
 * carries the PC of the next instruction the thread will fetch, and fetch
 * and commit do not move the PC past it. Control instructions cannot be
 * injected.
 *
 * Every injected instruction commits exactly once, in the order they were
 * injected. The injector keeps track of the ones in flight: when a squash
 * removes some of them (a mispredicted branch, a memory order violation,
 * a fault, ...) they are fetched again.
 *
 * A thread can be put in exclusive mode, where it only executes injected
 * instructions and never fetches from memory. The PC they carry then
 * doesn't matter, so each one gets its own instead. By default these
 * are consecutive addresses, which gives PC-indexed structures such as
 * the memory dependence predictor one entry per instruction, like a
 * straight-line program.
 *
 * Injected instructions that commit are reported through the commit
 * stage's "Commit" probe point like any other; DynInst::isInjected()
 * tells them apart.
 */
class InstInjector
{
  public:
    /** An instruction waiting to commit. */
    struct Entry
    {
        StaticInstPtr staticInst;
        /** The PC the instruction has when the thread is exclusive. */
        Addr pc;
    };

    InstInjector(CPU *_cpu);

    /**
     * Queue an instruction to be injected into a thread.
     *
     * @param tid The thread.
     * @param inst The instruction. It must not be a control instruction.
     */
    void inject(ThreadID tid, const StaticInstPtr &inst);

    /**
     * Queue an instruction and choose the PC it has when the thread is
     * exclusive, e.g., to give repeated instructions the same PC.
     */
    void inject(ThreadID tid, const StaticInstPtr &inst, Addr pc);

    /** Set the PC the next instruction injected into tid has when the
     * thread is exclusive. The ones after it get consecutive PCs. */
    void
    setNextPC(ThreadID tid, Addr pc)
    {
        nextPC[tid] = pc;
    }

    /** Make a thread execute only injected instructions, or stop it. */
    void setExclusive(ThreadID tid, bool exclusive);
    bool
    isExclusive(ThreadID tid) const
    {
        return exclusive[tid];
    }

    /**
     * Whether every injected instruction committed and every store left
     * the store queue, so that what they wrote is visible to functional
     * accesses.
     */
    bool done() const;

    /** Number of instructions injected into tid that haven't committed. */
    size_t
    numOutstanding(ThreadID tid) const
    {
        return queue[tid].numPending() + queue[tid].numInFlight();
    }

    /** @{ */
    /** Interface to the fetch stage. */
    bool
    hasPending(ThreadID tid) const
    {
        return queue[tid].hasPending();
    }
    const Entry &
    next(ThreadID tid) const
    {
        return queue[tid].next();
    }
    /** The next instruction was fetched as inst. */
    void fetched(const DynInstPtr &inst);
    /** Everything in tid younger than seq_num was squashed. */
    void squash(ThreadID tid, InstSeqNum seq_num);
    /** @} */

    /** Interface to the commit stage. */
    void committed(const DynInstPtr &inst);

  private:
    CPU *cpu;

    std::array<InjectQueue<Entry>, MaxThreads> queue;
    std::array<bool, MaxThreads> exclusive;
    /** The next PC to hand out for exclusive threads. Avoid 0, which
     * some components take to mean that there is no PC. */
    std::array<Addr, MaxThreads> nextPC;

    struct InjectorStats : public statistics::Group
    {
        InjectorStats(CPU *cpu);

        statistics::Scalar injected;
        statistics::Scalar fetched;
        statistics::Scalar squashed;
        statistics::Scalar committed;
    } stats;
};

} // namespace o3
} // namespace gem5

#endif // __CPU_O3_INST_INJECTOR_HH__
