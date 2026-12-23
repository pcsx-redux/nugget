/*

MIT License

Copyright (c) 2026 PCSX-Redux authors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

*/
#include "common/util/decoder.hh"
#include "common/util/encoder.hh"
#include "snitch_all.hpp"

using I = Mips::Decoder::Instruction;
using namespace Mips::Encoder;
using R = Mips::Reg;

namespace {
// Every instruction the encoder produces, paired with the mnemonic the decoder
// has to read back from it.
struct Case {
    uint32_t word;
    I::Mnemonic mnemonic;
    const char* name;
};

const Case cases[] = {
    {add(R::T0, R::T1, R::T2), I::ADD, "add"},
    {addu(R::T0, R::T1, R::T2), I::ADDU, "addu"},
    {addi(R::T0, R::T1, 0x1234), I::ADDI, "addi"},
    {addiu(R::T0, R::T1, -5), I::ADDIU, "addiu"},
    {andd(R::T0, R::T1, R::T2), I::AND, "and"},
    {andi(R::T0, R::T1, 0x55), I::ANDI, "andi"},
    {lui(R::T0, 0x8001), I::LUI, "lui"},
    {nor(R::T0, R::T1, R::T2), I::NOR, "nor"},
    {orr(R::T0, R::T1, R::T2), I::OR, "or"},
    {ori(R::T0, R::T1, 0x55), I::ORI, "ori"},
    {slt(R::T0, R::T1, R::T2), I::SLT, "slt"},
    {sltu(R::T0, R::T1, R::T2), I::SLTU, "sltu"},
    {slti(R::T0, R::T1, 7), I::SLTI, "slti"},
    {sltiu(R::T0, R::T1, 7), I::SLTIU, "sltiu"},
    {sub(R::T0, R::T1, R::T2), I::SUB, "sub"},
    {subu(R::T0, R::T1, R::T2), I::SUBU, "subu"},
    {xorr(R::T0, R::T1, R::T2), I::XOR, "xor"},
    {xori(R::T0, R::T1, 0x55), I::XORI, "xori"},

    {sll(R::T0, R::T1, 4), I::SLL, "sll"},
    {sllv(R::T0, R::T1, R::T2), I::SLLV, "sllv"},
    {sra(R::T0, R::T1, 4), I::SRA, "sra"},
    {srav(R::T0, R::T1, R::T2), I::SRAV, "srav"},
    {srl(R::T0, R::T1, 4), I::SRL, "srl"},
    {srlv(R::T0, R::T1, R::T2), I::SRLV, "srlv"},

    {div(R::T0, R::T1), I::DIV, "div"},
    {divu(R::T0, R::T1), I::DIVU, "divu"},
    {mfhi(R::T0), I::MFHI, "mfhi"},
    {mflo(R::T0), I::MFLO, "mflo"},
    {mthi(R::T0), I::MTHI, "mthi"},
    {mtlo(R::T0), I::MTLO, "mtlo"},
    {mult(R::T0, R::T1), I::MULT, "mult"},
    {multu(R::T0, R::T1), I::MULTU, "multu"},

    {beq(R::T0, R::T1, 0x40), I::BEQ, "beq"},
    {bne(R::T0, R::T1, 0x40), I::BNE, "bne"},
    {bgez(R::T0, 0x40), I::BGEZ, "bgez"},
    {bgezal(R::T0, 0x40), I::BGEZAL, "bgezal"},
    {bgtz(R::T0, 0x40), I::BGTZ, "bgtz"},
    {blez(R::T0, 0x40), I::BLEZ, "blez"},
    {bltz(R::T0, 0x40), I::BLTZ, "bltz"},
    {bltzal(R::T0, 0x40), I::BLTZAL, "bltzal"},
    {brk(0x101), I::BREAK, "break"},
    {j(0x80010000), I::J, "j"},
    {jal(0x80010000), I::JAL, "jal"},
    {jalr(R::T0), I::JALR, "jalr"},
    {jr(R::T0), I::JR, "jr"},
    {syscall(), I::SYSCALL, "syscall"},

    {lb(R::T0, 4, R::T1), I::LB, "lb"},
    {lbu(R::T0, 4, R::T1), I::LBU, "lbu"},
    {lh(R::T0, 4, R::T1), I::LH, "lh"},
    {lhu(R::T0, 4, R::T1), I::LHU, "lhu"},
    {lw(R::T0, 4, R::T1), I::LW, "lw"},
    {lwl(R::T0, 4, R::T1), I::LWL, "lwl"},
    {lwr(R::T0, 4, R::T1), I::LWR, "lwr"},
    {sb(R::T0, 4, R::T1), I::SB, "sb"},
    {sh(R::T0, 4, R::T1), I::SH, "sh"},
    {sw(R::T0, 4, R::T1), I::SW, "sw"},
    {swl(R::T0, 4, R::T1), I::SWL, "swl"},
    {swr(R::T0, 4, R::T1), I::SWR, "swr"},

    {mfc0(R::T0, 12), I::MFC0, "mfc0"},
    {mtc0(R::T0, 12), I::MTC0, "mtc0"},
    {rfe(), I::RFE, "rfe"},
};
}  // namespace

TEST_CASE("Decoder reads back every encoder instruction", "[decoder]") {
    for (const auto& c : cases) {
        INFO(c.name);
        CHECK(I(c.word).mnemonic() == c.mnemonic);
    }
}

TEST_CASE("Decoder reads register AND, OR and XOR", "[decoder]") {
    CHECK(I(0x012a4024).mnemonic() == I::AND);
    CHECK(I(0x012a4025).mnemonic() == I::OR);
    CHECK(I(0x012a4026).mnemonic() == I::XOR);
    CHECK(I(0x012a4027).mnemonic() == I::NOR);
}

namespace {
// Runs the real unaligned instructions at p. The nop covers the load delay.
uint32_t runLoad(bool left, const uint8_t* p, uint32_t reg) {
    if (left) {
        __asm__ volatile("lwl %0, 0(%1)\nnop" : "+r"(reg) : "r"(p) : "memory");
    } else {
        __asm__ volatile("lwr %0, 0(%1)\nnop" : "+r"(reg) : "r"(p) : "memory");
    }
    return reg;
}

void runStore(bool left, uint8_t* p, uint32_t reg) {
    if (left) {
        __asm__ volatile("swl %0, 0(%1)" : : "r"(reg), "r"(p) : "memory");
    } else {
        __asm__ volatile("swr %0, 0(%1)" : : "r"(reg), "r"(p) : "memory");
    }
}
}  // namespace

TEST_CASE("Decoder predicts what SWL and SWR write", "[decoder]") {
    constexpr uint32_t old = 0x11223344;
    constexpr uint32_t value = 0xa1b2c3d4;
    for (unsigned left = 0; left < 2; left++) {
        for (unsigned offset = 0; offset < 4; offset++) {
            volatile uint32_t words[3] = {old, old, old};
            uint8_t* p = reinterpret_cast<uint8_t*>(const_cast<uint32_t*>(&words[1])) + offset;
            runStore(left, p, value);

            // A negative displacement, so that the offset comes from the sum.
            Mips::GPRRegs gpr = {};
            gpr.n.t0 = value;
            gpr.n.t1 = reinterpret_cast<uint32_t>(p) + 5;
            const I insn(left ? swl(R::T0, -5, R::T1) : swr(R::T0, -5, R::T1));
            const uint32_t mask = insn.getStoreMask(gpr);
            const uint32_t stored = insn.getValueToStore(gpr, nullptr);

            INFO(left ? "swl " : "swr ", offset);
            CHECK(insn.getStoreAddress(gpr) == reinterpret_cast<uint32_t>(p));
            CHECK(((old & ~mask) | (stored & mask)) == words[1]);
            CHECK((stored & ~mask) == 0u);
            CHECK(words[0] == old);
            CHECK(words[2] == old);
        }
    }
}

TEST_CASE("Decoder knows which bytes LWL and LWR read", "[decoder]") {
    for (unsigned left = 0; left < 2; left++) {
        for (unsigned offset = 0; offset < 4; offset++) {
            // A byte is read if changing it changes the register.
            uint32_t readMask = 0;
            for (unsigned byte = 0; byte < 4; byte++) {
                volatile uint32_t word = 0;
                const uint8_t* p = reinterpret_cast<const uint8_t*>(const_cast<uint32_t*>(&word)) + offset;
                const uint32_t before = runLoad(left, p, 0x11223344);
                word = 0xffu << (byte * 8);
                if (runLoad(left, p, 0x11223344) != before) readMask |= 0xffu << (byte * 8);
            }

            Mips::GPRRegs gpr = {};
            gpr.n.t1 = 0x80010000 + offset + 5;
            const I insn(left ? lwl(R::T0, -5, R::T1) : lwr(R::T0, -5, R::T1));
            INFO(left ? "lwl " : "lwr ", offset);
            CHECK(insn.getLoadMask(gpr) == readMask);
        }
    }
}
