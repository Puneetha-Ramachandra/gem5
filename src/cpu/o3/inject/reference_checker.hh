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

#ifndef __CPU_O3_INJECT_REFERENCE_CHECKER_HH__
#define __CPU_O3_INJECT_REFERENCE_CHECKER_HH__

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "base/types.hh"
#include "cpu/o3/dyn_inst_ptr.hh"
#include "cpu/o3/limits.hh"
#include "cpu/static_inst_fwd.hh"

namespace gem5
{

namespace o3
{

class CPU;

/**
 * Checks the synthetic instructions injected into an O3 CPU against a
 * reference model that executes them one at a time, in program order.
 *
 * Every time one commits, the checker computes what it should have done
 * from the reference model's registers and memory, and compares that with
 * what the pipeline did: the value it wrote to its destination register,
 * and the address and size of its memory access. Any difference is a bug
 * in the pipeline, e.g., in renaming, store to load forwarding, memory
 * ordering or squash recovery. checkMemory() compares the memory the
 * instructions wrote at the end.
 *
 * The reference model takes the value of a register from the thread when
 * the first instruction that uses it is injected, and reads memory the
 * injected stores haven't written from the thread's address space, so the
 * thread must not execute anything but injected instructions (see
 * InstInjector::setExclusive()).
 */
class ReferenceChecker
{
  public:
    ReferenceChecker(CPU *cpu, const std::string &name);

    /** Call before injecting an instruction into a thread. */
    void injected(ThreadID tid, const StaticInst *inst);

    /**
     * Check an instruction that just committed.
     * @return Whether it did what the reference model expects. If it
     * didn't, the difference is reported with warn().
     */
    bool committed(const DynInstPtr &inst);

    /**
     * Compare the memory written by the injected stores with what
     * functional accesses read.
     * @return The number of bytes that differ.
     */
    size_t checkMemory(ThreadID tid);

    /** Number of instructions checked so far. */
    uint64_t
    numChecked() const
    {
        return checked;
    }

  private:
    CPU *cpu;
    const std::string _name;

    struct ThreadModel
    {
        /** The registers, and which of them the model knows. */
        std::vector<RegVal> regs;
        std::vector<bool> known;
        /** Bytes written by committed stores. Others still have the
         * value they had when the thread started. */
        std::map<Addr, uint8_t> mem;
        /** Number of injected instructions that committed. */
        uint64_t committed = 0;
    };
    ThreadModel threads[MaxThreads];

    uint64_t checked = 0;

    const std::string &
    name() const
    {
        return _name;
    }

    RegVal readMem(ThreadID tid, Addr addr, unsigned size);
    void writeMem(ThreadID tid, Addr addr, unsigned size, RegVal val);

    /** Report a difference. */
    void mismatch(const DynInstPtr &inst, uint64_t index,
                  const std::string &what);
};

} // namespace o3
} // namespace gem5

#endif // __CPU_O3_INJECT_REFERENCE_CHECKER_HH__
