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

#ifndef __CPU_O3_INJECT_INJECTOR_HH__
#define __CPU_O3_INJECT_INJECTOR_HH__

#include <memory>
#include <random>
#include <string>

#include "base/statistics.hh"
#include "base/types.hh"
#include "cpu/o3/dyn_inst_ptr.hh"
#include "cpu/o3/inject/reference_checker.hh"
#include "cpu/reg_class.hh"
#include "params/O3Injector.hh"
#include "sim/eventq.hh"
#include "sim/probe/probe_listener_object.hh"

namespace gem5
{

namespace o3
{

class CPU;

/**
 * Lets Python scripts inject synthetic instructions (see
 * synthetic_inst.hh) into an O3 CPU through its InstInjector.
 */
class Injector : public ProbeListenerObject
{
  public:
    PARAMS(O3Injector);
    Injector(const Params &params);

    void init() override;
    void regProbeListeners() override;

    /** @{ */
    /** Queue a synthetic instruction, see O3Injector.py. */
    void intOp(const std::string &func, RegIndex dest, RegIndex src1,
               RegIndex src2, const std::string &op_class, ThreadID tid);
    void loadImm(RegIndex dest, RegVal imm, ThreadID tid);
    void load(RegIndex dest, RegIndex base, int64_t offset, unsigned size,
              ThreadID tid);
    void store(RegIndex src, RegIndex base, int64_t offset, unsigned size,
               ThreadID tid);
    void nop(ThreadID tid);
    void fence(ThreadID tid);
    void flush(ThreadID tid);
    void serialize(ThreadID tid);
    /** @} */

    /** Set the PC of the next instruction injected into a thread. */
    void setPC(Addr pc, ThreadID tid);

    /** Map [vaddr, vaddr + size) into the address space of a thread's
     * process so that injected loads and stores can use it. */
    void mapMemory(Addr vaddr, Addr size, ThreadID tid);

    /** Number of instructions injected into tid that haven't committed. */
    size_t outstanding(ThreadID tid) const;

    /** The architectural value of an integer register. */
    RegVal readReg(RegIndex idx, ThreadID tid) const;

    /** The size byte little endian value at vaddr, read functionally. */
    RegVal readMem(Addr vaddr, unsigned size, ThreadID tid) const;

    /** @{ */
    /** Only with the reference checker, see O3Injector.py. */
    size_t checkMemory(ThreadID tid);
    uint64_t
    checkFailures() const
    {
        return failures;
    }
    /** @} */

  private:
    CPU *cpu;
    const bool exitWhenDone;

    void checkThread(ThreadID tid) const;

    /** The integer registers of a thread's ISA. */
    const RegClass &intRegs(ThreadID tid) const;

    void inject(ThreadID tid, StaticInst *inst);

    /** Called for every instruction that commits. */
    void committed(const DynInstPtr &inst);

    EventFunctionWrapper doneEvent;
    void checkDone();

    /** Checks the instructions if the check parameter is set. */
    std::unique_ptr<ReferenceChecker> checker;
    uint64_t failures = 0;

    /** @{ */
    /** Squash the whole pipeline at random times, see O3Injector.py. */
    const Cycles squashInterval;
    std::mt19937_64 rng;
    EventFunctionWrapper squashEvent;
    void scheduleSquash();
    void randomSquash();
    /** @} */

    struct InjectorStats : public statistics::Group
    {
        InjectorStats(statistics::Group *parent);

        statistics::Scalar randomSquashes;
    } stats;
};

} // namespace o3
} // namespace gem5

#endif // __CPU_O3_INJECT_INJECTOR_HH__
