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

#include "cpu/o3/inject/synthetic_inst.hh"

#include <type_traits>
#include <vector>

#include "base/cprintf.hh"
#include "base/logging.hh"
#include "cpu/exec_context.hh"
#include "mem/packet.hh"
#include "mem/request.hh"

namespace gem5
{

namespace o3
{

namespace synthetic
{

namespace
{

struct FuncInfo
{
    IntFunc func;
    const char *name;
    OpClass opClass;
};

const FuncInfo funcInfo[] = {
    {IntFunc::Add, "add", IntAluOp},  {IntFunc::Sub, "sub", IntAluOp},
    {IntFunc::Mul, "mul", IntMultOp}, {IntFunc::Div, "div", IntDivOp},
    {IntFunc::Rem, "rem", IntDivOp},  {IntFunc::And, "and", IntAluOp},
    {IntFunc::Or, "or", IntAluOp},    {IntFunc::Xor, "xor", IntAluOp},
    {IntFunc::Sll, "sll", IntAluOp},  {IntFunc::Srl, "srl", IntAluOp},
};

const FuncInfo &
info(IntFunc func)
{
    for (const auto &fi : funcInfo) {
        if (fi.func == func) {
            return fi;
        }
    }
    panic("Unknown synthetic integer function %d.", (int)func);
}

std::vector<bool>
allBytes(unsigned size)
{
    return std::vector<bool>(size, true);
}

} // anonymous namespace

IntFunc
parseIntFunc(const std::string &name)
{
    for (const auto &fi : funcInfo) {
        if (name == fi.name) {
            return fi.func;
        }
    }
    fatal("Unknown synthetic integer function '%s'.", name);
}

const char *
intFuncName(IntFunc func)
{
    return info(func).name;
}

OpClass
defaultOpClass(IntFunc func)
{
    return info(func).opClass;
}

RegVal
compute(IntFunc func, RegVal a, RegVal b)
{
    switch (func) {
        case IntFunc::Add:
            return a + b;
        case IntFunc::Sub:
            return a - b;
        case IntFunc::Mul:
            return a * b;
        case IntFunc::Div:
            return b ? a / b : ~RegVal(0);
        case IntFunc::Rem:
            return b ? a % b : a;
        case IntFunc::And:
            return a & b;
        case IntFunc::Or:
            return a | b;
        case IntFunc::Xor:
            return a ^ b;
        case IntFunc::Sll:
            return a << (b & 63);
        case IntFunc::Srl:
            return a >> (b & 63);
    }
    panic("Unknown synthetic integer function %d.", (int)func);
}

RegVal
readLE(const uint8_t *data, unsigned size)
{
    RegVal val = 0;
    for (unsigned i = 0; i < size; i++) {
        val |= RegVal(data[i]) << (8 * i);
    }
    return val;
}

void
writeLE(RegVal val, uint8_t *data, unsigned size)
{
    for (unsigned i = 0; i < size; i++) {
        data[i] = val >> (8 * i);
    }
}

SyntheticInst::SyntheticInst(const char *mnem, OpClass op_class)
    : StaticInst(mnem, op_class)
{
    setRegIdxArrays(reinterpret_cast<RegIdArrayPtr>(
                        &std::remove_pointer_t<decltype(this)>::srcRegs),
                    reinterpret_cast<RegIdArrayPtr>(
                        &std::remove_pointer_t<decltype(this)>::destRegs));
}

void
SyntheticInst::addSrc(const RegClass &reg_class, RegIndex idx)
{
    fatal_if(idx >= reg_class.numRegs(), "%s: there is no %s register %d.",
             mnemonic, reg_class.name(), idx);
    setSrcRegIdx(_numSrcRegs++, RegId(reg_class, idx));
}

void
SyntheticInst::addDest(const RegClass &reg_class, RegIndex idx)
{
    fatal_if(idx >= reg_class.numRegs(), "%s: there is no %s register %d.",
             mnemonic, reg_class.name(), idx);
    setDestRegIdx(_numDestRegs++, RegId(reg_class, idx));
    _numTypedDestRegs[reg_class.type()]++;
}

std::string
SyntheticInst::regName(const RegId &reg) const
{
    return reg.regClass().regName(reg);
}

IntOp::IntOp(IntFunc _func, OpClass op_class, const RegClass &reg_class,
             RegIndex dest, RegIndex src1, RegIndex src2)
    : SyntheticInst(intFuncName(_func), op_class), func(_func)
{
    addSrc(reg_class, src1);
    addSrc(reg_class, src2);
    addDest(reg_class, dest);
    flags[IsInteger] = true;
}

Fault
IntOp::execute(ExecContext *xc, trace::InstRecord *trace_data) const
{
    const RegVal result =
        compute(func, xc->getRegOperand(this, 0), xc->getRegOperand(this, 1));
    xc->setRegOperand(this, 0, result);
    return NoFault;
}

std::string
IntOp::generateDisassembly(Addr pc, const loader::SymbolTable *symtab) const
{
    return csprintf("syn.%s %s, %s, %s", mnemonic, regName(destRegIdx(0)),
                    regName(srcRegIdx(0)), regName(srcRegIdx(1)));
}

LoadImm::LoadImm(const RegClass &reg_class, RegIndex dest, RegVal _imm)
    : SyntheticInst("li", IntAluOp), imm(_imm)
{
    addDest(reg_class, dest);
    flags[IsInteger] = true;
}

Fault
LoadImm::execute(ExecContext *xc, trace::InstRecord *trace_data) const
{
    xc->setRegOperand(this, 0, imm);
    return NoFault;
}

std::string
LoadImm::generateDisassembly(Addr pc, const loader::SymbolTable *symtab) const
{
    return csprintf("syn.li %s, %#x", regName(destRegIdx(0)), imm);
}

MemInst::MemInst(const char *mnem, OpClass op_class, int64_t _offset,
                 unsigned access_size)
    : SyntheticInst(mnem, op_class), offset(_offset), accessSize(access_size)
{
    fatal_if(accessSize != 1 && accessSize != 2 && accessSize != 4 &&
                 accessSize != 8,
             "%s: cannot access %d bytes, only 1, 2, 4 or 8.", mnem,
             accessSize);
}

Addr
MemInst::effAddr(ExecContext *xc) const
{
    return xc->getRegOperand(this, 0) + offset;
}

Load::Load(const RegClass &reg_class, RegIndex dest, RegIndex base,
           int64_t offset, unsigned size)
    : MemInst("ld", MemReadOp, offset, size)
{
    addSrc(reg_class, base);
    addDest(reg_class, dest);
    flags[IsLoad] = true;
}

Fault
Load::execute(ExecContext *xc, trace::InstRecord *trace_data) const
{
    uint8_t data[8];
    Fault fault = xc->readMem(effAddr(xc), data, accessSize, Request::Flags(),
                              allBytes(accessSize));
    if (fault == NoFault) {
        xc->setRegOperand(this, 0, readLE(data, accessSize));
    }
    return fault;
}

Fault
Load::initiateAcc(ExecContext *xc, trace::InstRecord *trace_data) const
{
    return xc->initiateMemRead(effAddr(xc), accessSize, Request::Flags(),
                               allBytes(accessSize));
}

Fault
Load::completeAcc(Packet *pkt, ExecContext *xc,
                  trace::InstRecord *trace_data) const
{
    xc->setRegOperand(this, 0,
                      readLE(pkt->getConstPtr<uint8_t>(), accessSize));
    return NoFault;
}

std::string
Load::generateDisassembly(Addr pc, const loader::SymbolTable *symtab) const
{
    return csprintf("syn.ld%d %s, %d(%s)", accessSize, regName(destRegIdx(0)),
                    offset, regName(srcRegIdx(0)));
}

Store::Store(const RegClass &reg_class, RegIndex src, RegIndex base,
             int64_t offset, unsigned size)
    : MemInst("st", MemWriteOp, offset, size)
{
    addSrc(reg_class, base);
    addSrc(reg_class, src);
    flags[IsStore] = true;
}

Fault
Store::execute(ExecContext *xc, trace::InstRecord *trace_data) const
{
    return initiateAcc(xc, trace_data);
}

Fault
Store::initiateAcc(ExecContext *xc, trace::InstRecord *trace_data) const
{
    uint8_t data[8];
    writeLE(xc->getRegOperand(this, 1), data, accessSize);
    return xc->writeMem(data, accessSize, effAddr(xc), Request::Flags(),
                        nullptr, allBytes(accessSize));
}

Fault
Store::completeAcc(Packet *pkt, ExecContext *xc,
                   trace::InstRecord *trace_data) const
{
    return NoFault;
}

std::string
Store::generateDisassembly(Addr pc, const loader::SymbolTable *symtab) const
{
    return csprintf("syn.st%d %s, %d(%s)", accessSize, regName(srcRegIdx(1)),
                    offset, regName(srcRegIdx(0)));
}

namespace
{

const char *
markerName(Marker::Kind kind)
{
    switch (kind) {
        case Marker::Kind::Nop:
            return "nop";
        case Marker::Kind::Fence:
            return "fence";
        case Marker::Kind::Flush:
            return "flush";
        case Marker::Kind::Serialize:
            return "serialize";
    }
    panic("Unknown synthetic marker %d.", (int)kind);
}

} // anonymous namespace

Marker::Marker(Kind _kind)
    : SyntheticInst(markerName(_kind), No_OpClass), kind(_kind)
{
    switch (kind) {
        case Kind::Nop:
            flags[IsNop] = true;
            break;
        case Kind::Fence:
            flags[IsReadBarrier] = true;
            flags[IsWriteBarrier] = true;
            break;
        case Kind::Flush:
            flags[IsSquashAfter] = true;
            break;
        case Kind::Serialize:
            flags[IsNonSpeculative] = true;
            flags[IsSerializeAfter] = true;
            break;
    }
}

Fault
Marker::execute(ExecContext *xc, trace::InstRecord *trace_data) const
{
    return NoFault;
}

std::string
Marker::generateDisassembly(Addr pc, const loader::SymbolTable *symtab) const
{
    return csprintf("syn.%s", mnemonic);
}

} // namespace synthetic
} // namespace o3
} // namespace gem5
