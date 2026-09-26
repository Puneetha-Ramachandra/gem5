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

#include "cpu/o3/inject/injector.hh"

#include "arch/generic/isa.hh"
#include "base/intmath.hh"
#include "base/logging.hh"
#include "cpu/o3/cpu.hh"
#include "cpu/o3/dyn_inst.hh"
#include "cpu/o3/inject/synthetic_inst.hh"
#include "cpu/thread_context.hh"
#include "enums/OpClass.hh"
#include "mem/page_table.hh"
#include "mem/se_translating_port_proxy.hh"
#include "sim/full_system.hh"
#include "sim/process.hh"
#include "sim/sim_exit.hh"

namespace gem5
{

namespace o3
{

namespace
{

OpClass
parseOpClass(const std::string &name)
{
    for (int i = 0; i < enums::Num_OpClass; i++) {
        if (name == enums::OpClassStrings[i]) {
            return static_cast<OpClass>(i);
        }
    }
    fatal("Unknown op class '%s'.", name);
}

} // anonymous namespace

Injector::Injector(const Params &params)
    : ProbeListenerObject(params),
      cpu(params.cpu),
      exitWhenDone(params.exit_when_done),
      doneEvent([this] { checkDone(); }, name() + ".doneEvent"),
      squashInterval(params.squash_interval),
      rng(params.seed),
      squashEvent([this] { randomSquash(); }, name() + ".squashEvent"),
      stats(this)
{
    fatal_if(params.check && !params.exclusive,
             "%s: check needs exclusive to be set.", name());
    if (params.check) {
        checker = std::make_unique<ReferenceChecker>(cpu, name());
    }
}

void
Injector::init()
{
    ProbeListenerObject::init();
    for (ThreadID tid = 0; tid < cpu->numThreads; tid++) {
        cpu->injector.setExclusive(tid, params().exclusive);
    }
}

void
Injector::regProbeListeners()
{
    connectListener<ProbeListenerArg<Injector, DynInstPtr>>(
        this, "Commit", &Injector::committed);
}

void
Injector::checkThread(ThreadID tid) const
{
    fatal_if(tid < 0 || tid >= cpu->numThreads, "%s has no thread %d.",
             cpu->name(), tid);
}

const RegClass &
Injector::intRegs(ThreadID tid) const
{
    checkThread(tid);
    return *cpu->tcBase(tid)->getIsaPtr()->regClasses().at(IntRegClass);
}

void
Injector::inject(ThreadID tid, StaticInst *inst)
{
    StaticInstPtr ptr(inst);
    if (checker) {
        checker->injected(tid, inst);
    }
    cpu->injector.inject(tid, ptr);
    if (squashInterval && !squashEvent.scheduled()) {
        scheduleSquash();
    }
}

void
Injector::scheduleSquash()
{
    std::uniform_int_distribution<uint64_t> dist(1,
                                                 2 * uint64_t(squashInterval));
    schedule(squashEvent, cpu->clockEdge(Cycles(dist(rng))));
}

void
Injector::randomSquash()
{
    bool outstanding = false;
    for (ThreadID tid = 0; tid < cpu->numThreads; tid++) {
        if (!cpu->injector.numOutstanding(tid)) {
            continue;
        }
        outstanding = true;

        // Leave threads alone while they handle a trap or a squash is
        // already on its way.
        const ThreadState *thread = cpu->thread[tid];
        if (thread->trapPending || thread->noSquashFromTC) {
            continue;
        }
        cpu->squashFromTC(tid);
        stats.randomSquashes++;
    }

    // Stop once there's nothing left to squash.
    if (outstanding) {
        scheduleSquash();
    }
}

void
Injector::intOp(const std::string &func, RegIndex dest, RegIndex src1,
                RegIndex src2, const std::string &op_class, ThreadID tid)
{
    const synthetic::IntFunc f = synthetic::parseIntFunc(func);
    const OpClass cls = op_class.empty() ? synthetic::defaultOpClass(f)
                                         : parseOpClass(op_class);
    inject(tid, new synthetic::IntOp(f, cls, intRegs(tid), dest, src1, src2));
}

void
Injector::loadImm(RegIndex dest, RegVal imm, ThreadID tid)
{
    inject(tid, new synthetic::LoadImm(intRegs(tid), dest, imm));
}

void
Injector::load(RegIndex dest, RegIndex base, int64_t offset, unsigned size,
               ThreadID tid)
{
    inject(tid, new synthetic::Load(intRegs(tid), dest, base, offset, size));
}

void
Injector::store(RegIndex src, RegIndex base, int64_t offset, unsigned size,
                ThreadID tid)
{
    inject(tid, new synthetic::Store(intRegs(tid), src, base, offset, size));
}

void
Injector::nop(ThreadID tid)
{
    inject(tid, new synthetic::Marker(synthetic::Marker::Kind::Nop));
}

void
Injector::fence(ThreadID tid)
{
    inject(tid, new synthetic::Marker(synthetic::Marker::Kind::Fence));
}

void
Injector::flush(ThreadID tid)
{
    inject(tid, new synthetic::Marker(synthetic::Marker::Kind::Flush));
}

void
Injector::serialize(ThreadID tid)
{
    inject(tid, new synthetic::Marker(synthetic::Marker::Kind::Serialize));
}

void
Injector::setPC(Addr pc, ThreadID tid)
{
    checkThread(tid);
    cpu->injector.setNextPC(tid, pc);
}

void
Injector::mapMemory(Addr vaddr, Addr size, ThreadID tid)
{
    checkThread(tid);
    fatal_if(FullSystem, "%s: mapMemory() is only supported in SE mode.",
             name());
    Process *process = cpu->tcBase(tid)->getProcessPtr();
    fatal_if(!process, "%s: thread %d has no process.", name(), tid);

    const Addr page_size = process->pTable->pageSize();
    for (Addr page = roundDown(vaddr, page_size); page < vaddr + size;
         page += page_size) {
        if (!process->pTable->lookup(page)) {
            process->allocateMem(page, page_size);
        }
    }
}

size_t
Injector::outstanding(ThreadID tid) const
{
    checkThread(tid);
    return cpu->injector.numOutstanding(tid);
}

RegVal
Injector::readReg(RegIndex idx, ThreadID tid) const
{
    const RegClass &regs = intRegs(tid);
    fatal_if(idx >= regs.numRegs(), "%s: there is no %s register %d.", name(),
             regs.name(), idx);
    return cpu->tcBase(tid)->getReg(RegId(regs, idx));
}

RegVal
Injector::readMem(Addr vaddr, unsigned size, ThreadID tid) const
{
    checkThread(tid);
    fatal_if(size > sizeof(RegVal), "%s: cannot read %d bytes at once.",
             name(), size);
    uint8_t data[sizeof(RegVal)];
    SETranslatingPortProxy proxy(cpu->tcBase(tid),
                                 SETranslatingPortProxy::Never);
    proxy.readBlob(vaddr, data, size);
    return synthetic::readLE(data, size);
}

size_t
Injector::checkMemory(ThreadID tid)
{
    checkThread(tid);
    fatal_if(!checker, "%s: checkMemory() needs check=True.", name());
    fatal_if(!cpu->injector.done(),
             "%s: checkMemory() has to wait until the injected instructions "
             "are done.",
             name());
    return checker->checkMemory(tid);
}

void
Injector::committed(const DynInstPtr &inst)
{
    if (!inst->isInjected()) {
        return;
    }

    if (checker && !checker->committed(inst)) {
        failures++;
        exitSimulationLoopClassic("injection check failed");
        return;
    }

    if (exitWhenDone && !doneEvent.scheduled()) {
        schedule(doneEvent, curTick());
    }
}

void
Injector::checkDone()
{
    for (ThreadID tid = 0; tid < cpu->numThreads; tid++) {
        // More injected instructions will commit and check again.
        if (cpu->injector.numOutstanding(tid)) {
            return;
        }
    }

    // Wait for the stores to leave the store queue.
    if (!cpu->injector.done()) {
        schedule(doneEvent, cpu->clockEdge(Cycles(1)));
        return;
    }

    exitSimulationLoopClassic("injected instructions done");
}

Injector::InjectorStats::InjectorStats(statistics::Group *parent)
    : statistics::Group(parent),
      ADD_STAT(randomSquashes, statistics::units::Count::get(),
               "Number of times the pipeline was squashed at random")
{}

} // namespace o3
} // namespace gem5
