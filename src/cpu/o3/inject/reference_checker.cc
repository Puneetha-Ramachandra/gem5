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

#include "cpu/o3/inject/reference_checker.hh"

#include "base/cprintf.hh"
#include "base/logging.hh"
#include "cpu/o3/cpu.hh"
#include "cpu/o3/dyn_inst.hh"
#include "cpu/o3/inject/synthetic_inst.hh"
#include "cpu/thread_context.hh"
#include "mem/se_translating_port_proxy.hh"

namespace gem5
{

namespace o3
{

ReferenceChecker::ReferenceChecker(CPU *_cpu, const std::string &name)
    : cpu(_cpu), _name(name)
{}

void
ReferenceChecker::injected(ThreadID tid, const StaticInst *inst)
{
    fatal_if(!cpu->injector.isExclusive(tid),
             "%s: can only check the instructions of exclusive threads.",
             name());

    // Nothing wrote a register before the first instruction that uses it
    // was injected, so it still has the value it started with.
    ThreadModel &thread = threads[tid];
    gem5::ThreadContext *tc = cpu->tcBase(tid);
    auto learn = [&](const RegId &reg) {
        if (thread.regs.size() <= reg.index()) {
            thread.regs.resize(reg.index() + 1);
            thread.known.resize(reg.index() + 1);
        }
        if (!thread.known[reg.index()]) {
            thread.regs[reg.index()] = tc->getReg(reg);
            thread.known[reg.index()] = true;
        }
    };
    for (int i = 0; i < inst->numSrcRegs(); i++) {
        learn(inst->srcRegIdx(i));
    }
    for (int i = 0; i < inst->numDestRegs(); i++) {
        learn(inst->destRegIdx(i));
    }
}

RegVal
ReferenceChecker::readMem(ThreadID tid, Addr addr, unsigned size)
{
    ThreadModel &thread = threads[tid];

    // Start from what's in memory, which the thread hasn't changed except
    // where the committed stores wrote.
    uint8_t data[sizeof(RegVal)];
    SETranslatingPortProxy proxy(cpu->tcBase(tid),
                                 SETranslatingPortProxy::Never);
    proxy.readBlob(addr, data, size);
    for (unsigned i = 0; i < size; i++) {
        auto it = thread.mem.find(addr + i);
        if (it != thread.mem.end()) {
            data[i] = it->second;
        }
    }
    return synthetic::readLE(data, size);
}

void
ReferenceChecker::writeMem(ThreadID tid, Addr addr, unsigned size, RegVal val)
{
    uint8_t data[sizeof(RegVal)];
    synthetic::writeLE(val, data, size);
    for (unsigned i = 0; i < size; i++) {
        threads[tid].mem[addr + i] = data[i];
    }
}

void
ReferenceChecker::mismatch(const DynInstPtr &inst, uint64_t index,
                           const std::string &what)
{
    warn("%s: injected instruction %d, [sn:%llu] '%s', %s.", name(), index,
         inst->seqNum,
         inst->staticInst->disassemble(inst->pcState().instAddr()), what);
}

bool
ReferenceChecker::committed(const DynInstPtr &inst)
{
    const ThreadID tid = inst->threadNumber;
    ThreadModel &thread = threads[tid];
    const uint64_t index = thread.committed++;
    checked++;

    const StaticInst *si = inst->staticInst.get();
    panic_if(!dynamic_cast<const synthetic::SyntheticInst *>(si),
             "%s: cannot check %s, it isn't a synthetic instruction.", name(),
             si->disassemble(inst->pcState().instAddr()));

    auto src = [&](int i) { return thread.regs.at(si->srcRegIdx(i).index()); };

    bool ok = true;
    RegVal expected = 0;
    if (auto *op = dynamic_cast<const synthetic::IntOp *>(si)) {
        expected = synthetic::compute(op->func, src(0), src(1));
    } else if (auto *li = dynamic_cast<const synthetic::LoadImm *>(si)) {
        expected = li->imm;
    } else if (auto *mem = dynamic_cast<const synthetic::MemInst *>(si)) {
        const Addr addr = src(0) + mem->offset;
        if (!inst->effAddrValid() || inst->effAddr != addr ||
            inst->effSize != mem->accessSize) {
            mismatch(
                inst, index,
                csprintf("accessed %d bytes at %#x, expected %d bytes at %#x",
                         inst->effSize, inst->effAddr, mem->accessSize, addr));
            ok = false;
        }
        if (si->isLoad()) {
            expected = readMem(tid, addr, mem->accessSize);
        } else {
            writeMem(tid, addr, mem->accessSize, src(1));
        }
    }

    if (si->numDestRegs()) {
        const RegVal actual = cpu->getReg(inst->renamedDestIdx(0), tid);
        if (actual != expected) {
            mismatch(inst, index,
                     csprintf("wrote %#x to %s, expected %#x", actual,
                              si->destRegIdx(0), expected));
            ok = false;
        }
        // Carry on from the expected value, so that one difference
        // doesn't cascade.
        thread.regs.at(si->destRegIdx(0).index()) = expected;
    }
    return ok;
}

size_t
ReferenceChecker::checkMemory(ThreadID tid)
{
    SETranslatingPortProxy proxy(cpu->tcBase(tid),
                                 SETranslatingPortProxy::Never);
    size_t count = 0;
    for (const auto &[addr, expected] : threads[tid].mem) {
        uint8_t actual;
        proxy.readBlob(addr, &actual, 1);
        if (actual != expected) {
            if (count < 16) {
                warn("%s: memory at %#x is %#x, expected %#x.", name(), addr,
                     actual, expected);
            }
            count++;
        }
    }
    return count;
}

} // namespace o3
} // namespace gem5
