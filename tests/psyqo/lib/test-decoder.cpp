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
// has to read back from it. The three register-logical ops are the ones that
// used to decode as INVALID.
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
