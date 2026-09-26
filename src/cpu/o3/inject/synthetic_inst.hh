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

/**
 * @file
 * ISA independent instructions to inject into an O3 CPU.
 *
 * They use the integer registers of whichever ISA the CPU runs, named by
 * their index in that ISA's integer register class, and treat every value
 * as a 64 bit unsigned integer. Memory accesses are little endian and
 * move 1, 2, 4 or 8 bytes; loads zero extend.
 */

#ifndef __CPU_O3_INJECT_SYNTHETIC_INST_HH__
#define __CPU_O3_INJECT_SYNTHETIC_INST_HH__

#include <cstdint>
#include <string>

#include "base/types.hh"
#include "cpu/op_class.hh"
#include "cpu/reg_class.hh"
#include "cpu/static_inst.hh"

namespace gem5
{

namespace o3
{

namespace synthetic
{

/** The operations IntOp can perform. */
enum class IntFunc
{
    Add,
    Sub,
    Mul,
    /** Unsigned division. Dividing by 0 gives all ones. */
    Div,
    /** Unsigned remainder. The remainder of a division by 0 is the
     * dividend. */
    Rem,
    And,
    Or,
    Xor,
    /** Shifts use the low 6 bits of the second operand. */
    Sll,
    Srl
};

/** Parse the name of an IntFunc, e.g., "add". */
IntFunc parseIntFunc(const std::string &name);
const char *intFuncName(IntFunc func);

/** The result of an IntOp. */
RegVal compute(IntFunc func, RegVal a, RegVal b);

/** The function unit class IntOps use by default. */
OpClass defaultOpClass(IntFunc func);

/** The value of the first size bytes at data, little endian. */
RegVal readLE(const uint8_t *data, unsigned size);

/** Store the low size bytes of val at data, little endian. */
void writeLE(RegVal val, uint8_t *data, unsigned size);

/**
 * Base class of the synthetic instructions: up to two integer sources
 * and one integer destination.
 */
class SyntheticInst : public StaticInst
{
  protected:
    RegId srcRegs[2];
    RegId destRegs[1];

    SyntheticInst(const char *mnem, OpClass op_class);

    void addSrc(const RegClass &reg_class, RegIndex idx);
    void addDest(const RegClass &reg_class, RegIndex idx);

    std::string regName(const RegId &reg) const;

  public:
    /** Injected instructions don't move the PC. */
    void
    advancePC(PCStateBase &pc) const override
    {}
};

/** dest = func(src1, src2) */
class IntOp : public SyntheticInst
{
  public:
    const IntFunc func;

    IntOp(IntFunc func, OpClass op_class, const RegClass &reg_class,
          RegIndex dest, RegIndex src1, RegIndex src2);

    Fault execute(ExecContext *xc,
                  trace::InstRecord *trace_data) const override;

  protected:
    std::string
    generateDisassembly(Addr pc,
                        const loader::SymbolTable *symtab) const override;
};

/** dest = imm */
class LoadImm : public SyntheticInst
{
  public:
    const RegVal imm;

    LoadImm(const RegClass &reg_class, RegIndex dest, RegVal imm);

    Fault execute(ExecContext *xc,
                  trace::InstRecord *trace_data) const override;

  protected:
    std::string
    generateDisassembly(Addr pc,
                        const loader::SymbolTable *symtab) const override;
};

/** Common part of loads and stores: the address is base + offset. */
class MemInst : public SyntheticInst
{
  public:
    const int64_t offset;
    /** Number of bytes accessed. */
    const unsigned accessSize;

  protected:
    MemInst(const char *mnem, OpClass op_class, int64_t offset,
            unsigned access_size);

    /** The address the instruction accesses. The base register is the
     * first source. */
    Addr effAddr(ExecContext *xc) const;
};

/** dest = memory[base + offset] */
class Load : public MemInst
{
  public:
    Load(const RegClass &reg_class, RegIndex dest, RegIndex base,
         int64_t offset, unsigned size);

    Fault execute(ExecContext *xc,
                  trace::InstRecord *trace_data) const override;
    Fault initiateAcc(ExecContext *xc,
                      trace::InstRecord *trace_data) const override;
    Fault completeAcc(Packet *pkt, ExecContext *xc,
                      trace::InstRecord *trace_data) const override;

  protected:
    std::string
    generateDisassembly(Addr pc,
                        const loader::SymbolTable *symtab) const override;
};

/** memory[base + offset] = src */
class Store : public MemInst
{
  public:
    Store(const RegClass &reg_class, RegIndex src, RegIndex base,
          int64_t offset, unsigned size);

    Fault execute(ExecContext *xc,
                  trace::InstRecord *trace_data) const override;
    Fault initiateAcc(ExecContext *xc,
                      trace::InstRecord *trace_data) const override;
    Fault completeAcc(Packet *pkt, ExecContext *xc,
                      trace::InstRecord *trace_data) const override;

  protected:
    std::string
    generateDisassembly(Addr pc,
                        const loader::SymbolTable *symtab) const override;
};

/**
 * An instruction with no operands and no effect on architectural state.
 * Its flags make the pipeline treat it specially.
 */
class Marker : public SyntheticInst
{
  public:
    enum class Kind
    {
        /** Does nothing. */
        Nop,
        /** A full memory barrier. */
        Fence,
        /** Squashes every younger instruction once it commits. */
        Flush,
        /** Executes non-speculatively and serializes the instructions
         * after it. */
        Serialize
    };

    const Kind kind;

    explicit Marker(Kind kind);

    Fault execute(ExecContext *xc,
                  trace::InstRecord *trace_data) const override;

  protected:
    std::string
    generateDisassembly(Addr pc,
                        const loader::SymbolTable *symtab) const override;
};

} // namespace synthetic
} // namespace o3
} // namespace gem5

#endif // __CPU_O3_INJECT_SYNTHETIC_INST_HH__
