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

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "../exception-state/frag.h"
#include "exotic/cester.h"

// clang-format off

// What the CPU does with every opcode number and every operand bit that has no
// documented meaning, and what a lo/hi write right behind a lo/hi read does.
//
// Opcodes run uncached (KSEG1) and from the i-cache (KSEG0), except where a
// test says otherwise. Each mismatch prints a line; the tests assert there are
// none, and how many opcodes they went through.

CESTER_BODY(
    static const uint32_t s_segs[2] = {KSEG1, KSEG0};
    static uint32_t s_ops[FRAG_WORDS];
    static unsigned s_n;
    static unsigned s_bad;
    static unsigned s_checked;
    static uint32_t s_mark;
    static uint32_t s_data[2];

#define RRR(rs, rt, rd, funct) (((rs) << 21) | ((rt) << 16) | ((rd) << 11) | (funct))
    static void op(uint32_t o) { s_ops[s_n++] = o; }
    static void nops(unsigned n) { while (n--) op(OP_NOP); }
    static void retBy(unsigned reg) { op(OP_JR(reg)); op(OP_ADDIU(FP, 0, s_mark)); }
    static uint32_t at(uint32_t seg, unsigned index) { return ALIAS(s_code + index, seg); }
    static void begin() {
        fragInit();
        trapClear();
        s_n = 0;
        s_mark = (s_mark & 0xfff) + 0x1001;
    }
    static void run(uint32_t seg) {
        fragLoad(s_ops, s_n);
        trapRun(ALIAS(s_code, seg), seg == KSEG1 ? 1 : 2);
        if (s_beforeBad) s_bad++;
    }
    static unsigned exc() { return s_trap.count ? excCode() : s_trap.regs[FP] == s_mark ? NONE : LOST; }
    static void expect(const char * what, uint32_t opcode, uint32_t seg, uint32_t want, uint32_t got) {
        s_checked++;
        if (want == got) return;
        s_bad++;
        ramsyscall_printf("  %s: opcode %08x seg=%08x: expected %08x, got %08x\n", what, opcode, seg, want, got);
    }

    // Runs one opcode with all coprocessors usable, and checks which exception
    // it raises, if any, and that the exception points at it.
    static void raises(uint32_t opcode, uint32_t want) {
        for (unsigned s = 0; s < 2; s++) {
            begin();
            s_trap.sr |= 0xf0000000u;
            s_trap.in[0] = (uint32_t)s_data;
            nops(4);
            op(opcode);
            nops(4);
            retBy(RA);
            run(s_segs[s]);
            expect("exception", opcode, s_segs[s], want, exc());
            if (want != NONE) expect("EPC", opcode, s_segs[s], at(s_segs[s], 4), s_trap.epc);
        }
    }

    // Runs all moves, branches and commands of cop1 to cop3 with the CU bit of
    // that coprocessor set or clear. The exceptions before leave another CE.
    static void cop123(unsigned usable) {
        for (unsigned cop = 1; cop < 4; cop++) for (unsigned i = 0; i < 80; i++) for (unsigned s = 0; s < 2; s++) {
            uint32_t opcode = 0x40000000u | (cop << 26);
            opcode |= i < 16 ? (i << 21) | (V0 << 16) | ((i & 8) ? 1 : 3 << 11) : 0x02000000u | (i - 16);
            begin();
            s_before.ce = cop == 1 ? 2 : 1;
            s_trap.sr |= 0xf0000000u;
            if (!usable) s_trap.sr &= ~(0x10000000u << cop);
            nops(4);
            op(opcode);
            nops(4);
            retBy(RA);
            run(s_segs[s]);
            expect("exception", opcode, s_segs[s], usable ? NONE : CPU, exc());
            if (usable || !s_trap.count) continue;
            expect("CE", opcode, s_segs[s], cop, causeCE());
            expect("EPC", opcode, s_segs[s], at(s_segs[s], 4), s_trap.epc);
        }
    }

    // Runs one opcode in the middle of known register values and collects
    // everything it can change.
    enum { STATE = 13 };
    static void state(uint32_t opcode, uint32_t seg, uint32_t * out) {
        begin();
        s_trap.sr |= 0x14;
        s_trap.in[0] = 0x12345678;
        s_trap.in[1] = 7;
        s_trap.in[2] = at(seg, 40);
        s_trap.in[3] = 0x00a5a5a4;
        op(OP_MOVE(T9, RA));
        op(OP_ADDIU(V0, 0, 0x55));
        op(OP_ADDIU(V1, 0, 0));
        op((A0 << 21) | 0x11);  // mthi
        op((A1 << 21) | 0x13);  // mtlo
        op(OP_MTC2(A0, 14));
        op(OP_CTC2(A1, 5));
        op(OP_MTC0(A3, 3));
        while (s_n < 20) op(OP_NOP);
        op(opcode);
        op(OP_NOP);
        op(OP_ADDIU(V1, V1, 1));
        while (s_n < 40) op(OP_NOP);
        op(OP_ADDIU(V1, V1, 2));  // jumps in the table land here
        op((8 << 11) | 0x10);     // mfhi t0
        op((9 << 11) | 0x12);     // mflo t1
        op(OP_MFC0(10, 3));
        op(OP_NOP);
        op(OP_MFC2(11, 14));
        op(OP_CFC2(12, 5));
        op(OP_MFC0(13, 12));
        nops(2);
        op(OP_MOVE(14, RA));
        retBy(T9);
        run(seg);
        out[0] = exc();
        out[1] = s_trap.regs[V0];
        out[2] = s_trap.regs[V1];
        for (unsigned i = 0; i < 7; i++) out[3 + i] = s_trap.regs[8 + i];
        out[9] -= out[9] >= at(seg, 0) && out[9] < at(seg, FRAG_WORDS) ? at(seg, 0) : out[9];
        out[10] = s_trap.regs[A0];
        out[11] = s_trap.regs[A1];
        out[12] = s_trap.regs[A3];
    }
)

CESTER_BEFORE_EACH(opcodes, testname, testindex,
    s_bad = 0;
    s_checked = 0;
)

// All primary opcodes and SPECIAL functions without a meaning raise a Reserved
// Instruction exception, whatever is in the other bits.
CESTER_TEST(reserved_opcodes, opcodes,
    static const uint8_t primary[24] = {0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f,
        0x27, 0x2c, 0x2d, 0x2f, 0x34, 0x35, 0x36, 0x37, 0x3c, 0x3d, 0x3e, 0x3f};
    static const uint8_t special[36] = {0x01, 0x05, 0x0a, 0x0b, 0x0e, 0x0f, 0x14, 0x15, 0x16, 0x17, 0x1c, 0x1d, 0x1e, 0x1f,
        0x28, 0x29, 0x2c, 0x2d, 0x2e, 0x2f, 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x3b,
        0x3c, 0x3d, 0x3e, 0x3f};
    static const uint32_t fill[3] = {0, 0x03ffffff, 0x01555555};
    for (unsigned f = 0; f < 3; f++) {
        for (unsigned i = 0; i < 24; i++) raises(((uint32_t)primary[i] << 26) | fill[f], RI);
        for (unsigned i = 0; i < 36; i++) raises((fill[f] & 0x03ffffc0) | special[i], RI);
    }
    raises(OP_NOP, NONE);
    cester_assert_uint_eq(0, s_bad);
    cester_assert_uint_eq(3 * 60 * 4 + 2, s_checked);
)

// The cop0 opcodes with bit 25 set look at bits 0-4 only: 1, 2, 6 and 8, the TLB
// opcodes of other CPUs, raise the exception, and the rest does not.
CESTER_MAYBE_TEST(cop0_commands, opcodes,
    for (unsigned f = 0; f < 64; f++) {
        unsigned low = f & 31;
        uint32_t want = low == 1 || low == 2 || low == 6 || low == 8 ? RI : NONE;
        raises(0x42000000u | f, want);
        raises(0x43ffffc0u | f, want);
    }
    cester_assert_uint_eq(0, s_bad);
)

// 10h and 30h are RFE. The others leave SR alone. KSEG0 only.
CESTER_MAYBE_TEST(cop0_commands_and_sr, opcodes,
    for (unsigned f = 0; f < 64; f++) {
        unsigned low = f & 31;
        if (low == 1 || low == 2 || low == 6 || low == 8) continue;
        begin();
        s_trap.sr |= 0x14;
        op(0x42000000u | f);
        nops(3);
        op(OP_MFC0(V0, 12));
        nops(2);
        retBy(RA);
        run(KSEG0);
        expect("SR bits 0-5", 0x42000000u | f, KSEG0, low == 0x10 ? 0x15 : 0x14, s_trap.regs[V0] & 0x3f);
    }
    cester_assert_uint_eq(0, s_bad);
    cester_assert_uint_eq(56, s_checked);
)

// Bits 25-21 of a coprocessor opcode. 8 and 0Ch are the branches (rt=0: taken).
// CFC0 and CTC0 are reserved. The other odd values do nothing, and don't write
// the register in rt.
CESTER_MAYBE_TEST(coprocessor_moves, opcodes,
    for (unsigned cop = 0; cop < 4; cop++) for (unsigned rs = 0; rs < 16; rs++) for (unsigned s = 0; s < 2; s++) {
        if (rs < 8 && !(rs & 1) && !(cop == 0 && (rs == 2 || rs == 6))) continue;
        uint32_t opcode = 0x40000000u | (cop << 26) | (rs << 21);
        uint32_t seg = s_segs[s];
        begin();
        s_trap.sr |= 0xf0000000u;
        op(OP_ADDIU(V0, 0, 0x123));
        op(OP_ADDIU(V1, 0, 0));
        op((rs & 8) ? opcode | 2 : opcode | (V0 << 16) | (3 << 11));
        op(OP_NOP);
        op(OP_ADDIU(V1, 0, 1));
        nops(2);
        retBy(RA);
        run(seg);
        if (cop == 0 && rs < 8 && !(rs & 1)) {
            expect("exception", opcode, seg, RI, exc());
            continue;
        }
        expect("exception", opcode, seg, NONE, exc());
        expect("not taken", opcode, seg, rs == 8 || rs == 12 ? 0 : 1, s_trap.regs[V1]);
        expect("rt", opcode, seg, 0x123, s_trap.regs[V0]);
    }
    cester_assert_uint_eq(0, s_bad);
)

// Which cop0 opcodes need SR.CU0: MFC0, MTC0 and RFE in user mode, and the
// branches in kernel mode too. A reserved opcode raises its own exception
// whatever the mode and CU0 are, and one that does nothing never raises any.
// User mode can't run code in KSEG0 or KSEG1, so this one runs in KUSEG.
CESTER_MAYBE_TEST(cop0_usable, opcodes,
    static const struct { uint32_t user, cu0; } modes[4] = {{0, 0}, {0, 1}, {1, 0}, {1, 1}};
    for (unsigned m = 0; m < 4; m++) for (unsigned i = 0; i < 48; i++) {
        unsigned low = i - 16;
        uint32_t opcode = i < 16 ? 0x40000000u | (i << 21) | (V0 << 16) | ((i & 8) ? 2 : 3 << 11) : 0x42000000u | low;
        unsigned reserved = i < 16 ? i == 2 || i == 6 : low == 1 || low == 2 || low == 6 || low == 8;
        unsigned branch = i == 8 || i == 12;
        unsigned access = i == 0 || i == 4 || low == 0x10;
        uint32_t want = reserved ? RI : !modes[m].cu0 && (branch || (access && modes[m].user)) ? CPU : SYS;
        begin();
        uint32_t sr = (s_trap.sr & 0x0fffffc0u) | (modes[m].cu0 << 28) | (modes[m].user << 3);
        uint32_t entry = at(KUSEG, 10);
        op(OP_LUI(V0, sr >> 16));
        op(OP_ORI(V0, V0, sr));
        op(OP_LUI(V1, entry >> 16));
        op(OP_ORI(V1, V1, entry));
        op(OP_MTC0(V0, 12));
        nops(3);
        op(OP_JR(V1));
        op(0x42000010u);  // rfe
        op(OP_NOP);
        op(opcode);
        nops(2);
        op(OP_SYSCALL);
        run(KUSEG);
        const char * what = modes[m].user ? modes[m].cu0 ? "user mode, CU0=1" : "user mode, CU0=0" :
                                            modes[m].cu0 ? "kernel mode, CU0=1" : "kernel mode, CU0=0";
        expect(what, opcode, KUSEG, want, exc());
        expect("EPC", opcode, KUSEG, at(KUSEG, want == SYS ? 14 : 11), s_trap.epc);
        expect("CE", opcode, KUSEG, 0, want == CPU ? causeCE() : 0);
    }
    cester_assert_uint_eq(0, s_bad);
    cester_assert_uint_eq(4 * 48 * 3, s_checked);
)

// MFC0 and MTC0, by register. Those of the TLB, 0 to 2, 4 and 10, are reserved
// instructions, also where the others raise a coprocessor unusable exception,
// in user mode without CU0. 16 to 31 never raise any.
CESTER_MAYBE_TEST(cop0_usable_by_register, opcodes,
    for (unsigned m = 0; m < 4; m++) for (unsigned i = 0; i < 64; i++) {
        unsigned reg = i & 31;
        unsigned cu0 = m & 1;
        unsigned user = m >> 1;
        uint32_t opcode = i < 32 ? OP_MFC0(A0, reg) : OP_MTC0(A0, reg);
        uint32_t want = reg < 3 || reg == 4 || reg == 10 ? RI : reg < 16 && user && !cu0 ? CPU : SYS;
        begin();
        uint32_t sr = (s_trap.sr & 0x0fffffc0u) | (cu0 << 28) | (user << 3);
        uint32_t entry = at(KUSEG, 10);
        // what SR is after the RFE, and 0 for the others
        s_trap.in[0] = reg == 12 ? (sr & ~15) | ((sr >> 2) & 15) : 0;
        op(OP_LUI(V0, sr >> 16));
        op(OP_ORI(V0, V0, sr));
        op(OP_LUI(V1, entry >> 16));
        op(OP_ORI(V1, V1, entry));
        op(OP_MTC0(V0, 12));
        nops(3);
        op(OP_JR(V1));
        op(0x42000010u);  // rfe
        op(OP_NOP);
        op(opcode);
        nops(2);
        op(OP_SYSCALL);
        run(KUSEG);
        const char * what = user ? cu0 ? "user mode, CU0=1" : "user mode, CU0=0" :
                                   cu0 ? "kernel mode, CU0=1" : "kernel mode, CU0=0";
        expect(what, opcode, KUSEG, want, exc());
        expect("EPC", opcode, KUSEG, at(KUSEG, want == SYS ? 14 : 11), s_trap.epc);
    }
    cester_assert_uint_eq(0, s_bad);
    cester_assert_uint_eq(4 * 64 * 2, s_checked);
)

// The opcodes of the other coprocessors, primary opcodes 11h-13h, need their CU
// bit, and so do the ones that do nothing.
CESTER_TEST(cop123_without_cu_bit, opcodes,
    cop123(0);
    cester_assert_uint_eq(0, s_bad);
    cester_assert_uint_eq(3 * 80 * 2 * 3, s_checked);
)

// With the bit set, none of them raises anything.
CESTER_MAYBE_TEST(cop123_with_cu_bit, opcodes,
    cop123(1);
    cester_assert_uint_eq(0, s_bad);
    cester_assert_uint_eq(3 * 80 * 2, s_checked);
)

// REGIMM: bit 0 of rt picks BLTZ or BGEZ. Only 10h and 11h write $ra.
CESTER_TEST(regimm, opcodes,
    static const uint32_t values[3] = {0xffffffff, 0, 1};
    for (unsigned s = 0; s < 2; s++) for (unsigned v = 0; v < 3; v++) for (unsigned rt = 0; rt < 32; rt++) {
        uint32_t opcode = OP_I(0x01, A0, rt, 3);
        begin();
        s_trap.in[0] = values[v];
        op(OP_MOVE(T9, RA));
        op(OP_ADDIU(V0, 0, 0));
        op(opcode);
        op(OP_NOP);
        op(OP_ADDIU(V0, 0, 1));
        op(OP_NOP);
        op(OP_MOVE(V1, RA));
        retBy(T9);
        run(s_segs[s]);
        expect("exception", opcode, s_segs[s], NONE, exc());
        expect("not taken", opcode, s_segs[s], (v == 0) == (rt & 1), s_trap.regs[V0]);
        expect("linked", opcode, s_segs[s], (rt & 0x1e) == 0x10, s_trap.regs[V1] == at(s_segs[s], 4));
    }
    cester_assert_uint_eq(0, s_bad);
    cester_assert_uint_eq(2 * 3 * 32 * 3, s_checked);
)

// The rt field of BLEZ and BGTZ is not ignored: the comparison is with that
// register. BLEZ jumps if rs is negative or equal to rt, BGTZ if neither.
CESTER_MAYBE_TEST(blez_bgtz_compare_with_rt, opcodes,
    static const uint32_t values[6] = {0, 1, 7, 0xffffffff, 0x80000000, 0x7fffffff};
    for (unsigned s = 0; s < 2; s++) for (unsigned o = 0; o < 2; o++)
    for (unsigned a = 0; a < 6; a++) for (unsigned b = 0; b < 6; b++) {
        uint32_t opcode = OP_I(6 + o, A0, A1, 2);
        begin();
        s_trap.in[0] = values[a];
        s_trap.in[1] = values[b];
        op(OP_ADDIU(V0, 0, 0));
        op(opcode);
        op(OP_NOP);
        op(OP_ADDIU(V0, 0, 1));
        op(OP_NOP);
        retBy(RA);
        run(s_segs[s]);
        unsigned blez = (int32_t)values[a] < 0 || a == b;
        expect("exception", opcode, s_segs[s], NONE, exc());
        expect("not taken", opcode, s_segs[s], o ? blez : !blez, s_trap.regs[V0]);
    }
    cester_assert_uint_eq(0, s_bad);
    cester_assert_uint_eq(2 * 2 * 36 * 2, s_checked);
)

// The unused bits of all other opcodes are ignored. Each opcode runs with all
// its unused bits set, and with each of them alone.
CESTER_MAYBE_TEST(unused_operand_bits, opcodes,
    static const struct { uint32_t opcode, unused; } arms[] = {
        {RRR(0, A0, V0, 0x00) | 0xc0, 0x03e00000}, {RRR(0, A0, V0, 0x02) | 0xc0, 0x03e00000},  // sll, srl
        {RRR(0, A0, V0, 0x03) | 0xc0, 0x03e00000},                                             // sra
        {RRR(A1, A0, V0, 0x04), 0x07c0}, {RRR(A1, A0, V0, 0x06), 0x07c0}, {RRR(A1, A0, V0, 0x07), 0x07c0},
        {RRR(A2, 0, 0, 0x08), 0x001fffc0}, {RRR(A2, 0, V0, 0x09), 0x001f07c0},                 // jr, jalr
        {RRR(0, 0, V0, 0x10), 0x03ff07c0}, {RRR(A3, 0, 0, 0x11), 0x001fffc0},                  // mfhi, mthi
        {RRR(0, 0, V0, 0x12), 0x03ff07c0}, {RRR(A3, 0, 0, 0x13), 0x001fffc0},                  // mflo, mtlo
        {RRR(A0, A3, 0, 0x18), 0xffc0}, {RRR(A0, A3, 0, 0x19), 0xffc0},                        // mult, multu
        {RRR(A0, A1, 0, 0x1a), 0xffc0}, {RRR(A0, A1, 0, 0x1b), 0xffc0},                        // div, divu
        {RRR(A0, A1, V0, 0x20), 0x07c0}, {RRR(A0, A1, V0, 0x21), 0x07c0}, {RRR(A0, A1, V0, 0x22), 0x07c0},
        {RRR(A0, A1, V0, 0x23), 0x07c0}, {RRR(A0, A1, V0, 0x24), 0x07c0}, {RRR(A0, A1, V0, 0x25), 0x07c0},
        {RRR(A0, A1, V0, 0x26), 0x07c0}, {RRR(A0, A1, V0, 0x27), 0x07c0}, {RRR(A1, A0, V0, 0x2a), 0x07c0},
        {RRR(A1, A0, V0, 0x2b), 0x07c0}, {OP_LUI(V0, 0x1234), 0x03e00000},
        {OP_MFC0(V0, 3), 0x07ff}, {OP_MTC0(A0, 3), 0x07ff}, {OP_MFC2(V0, 14), 0x07ff}, {OP_CFC2(V0, 5), 0x07ff},
        {OP_MTC2(A3, 14), 0x07ff}, {OP_CTC2(A3, 5), 0x07ff}, {0x42000010, 0x01ffffc0}};        // rfe
    static uint32_t clean[STATE], nop[STATE], dirty[STATE];
    unsigned effects = 0;
    for (unsigned s = 0; s < 2; s++) for (unsigned a = 0; a < sizeof(arms) / sizeof(arms[0]); a++) {
        state(OP_NOP, s_segs[s], nop);
        state(arms[a].opcode, s_segs[s], clean);
        expect("exception", arms[a].opcode, s_segs[s], NONE, clean[0]);
        for (unsigned i = 0; i < STATE; i++) if (nop[i] != clean[i]) { effects++; break; }
        for (int bit = -1; bit < 26; bit++) {
            uint32_t set = bit < 0 ? arms[a].unused : arms[a].unused & (1u << bit);
            if (!set) continue;
            state(arms[a].opcode | set, s_segs[s], dirty);
            for (unsigned i = 0; i < STATE; i++) expect("state", arms[a].opcode | set, s_segs[s], clean[i], dirty[i]);
        }
    }
    // every opcode in the list did something that this can see
    cester_assert_uint_eq(2 * sizeof(arms) / sizeof(arms[0]), effects);
    cester_assert_uint_eq(0, s_bad);
)

// Reading lo or hi and writing them with the next opcode is safe on this CPU,
// though compilers keep two opcodes between them. An interrupt taken on the
// read, on the write or around them does not change the value read either.
CESTER_MAYBE_TEST(lohi_read_then_write, opcodes,
    static const uint32_t writes[6] = {RRR(A1, A1, 0, 0x18), RRR(A1, A1, 0, 0x19), RRR(A1, T0, 0, 0x1a),
                                       RRR(A1, T0, 0, 0x1b), RRR(A1, 0, 0, 0x13), RRR(A1, 0, 0, 0x11)};
    unsigned onRead = 0;
    unsigned onWrite = 0;
    for (unsigned s = 0; s < 2; s++) for (unsigned hi = 0; hi < 2; hi++) for (unsigned w = 0; w < 6; w++)
    for (unsigned gap = 0; gap < 3; gap++) for (unsigned pad = 0; pad < 5; pad++) {
        uint32_t seg = s_segs[s];
        begin();
        s_trap.resume = 1;
        s_trap.in[0] = 0x0badf00d;
        s_trap.in[1] = 0x01234567;
        s_trap.t0 = 0x1111;
        // with pad = 4 there is no interrupt
        s_trap.in[3] = pad == 4 ? 0 : 0x100;
        s_trap.in[2] = s_trap.sr | 0x101;
        op(OP_MTC0(A3, 13));
        op(RRR(A0, 0, 0, 0x11));
        op(RRR(A0, 0, 0, 0x13));
        nops(5);
        // the software interrupt is taken on the second opcode after this one
        op(OP_MTC0(A2, 12));
        nops(pad);
        unsigned read = s_n;
        op(RRR(0, 0, V0, hi ? 0x10 : 0x12));
        nops(gap);
        unsigned write = s_n;
        op(writes[w]);
        nops(3);
        op(RRR(0, 0, V1, w == 5 ? 0x10 : 0x12));
        retBy(RA);
        run(seg);
        expect("value read", writes[w], seg, 0x0badf00d, s_trap.regs[V0]);
        // the write did happen
        expect("value written", writes[w], seg, w < 2 ? 0x01234567u * 0x01234567u : w < 4 ? 0x01234567u / 0x1111u : 0x01234567u, s_trap.regs[V1]);
        expect("end", writes[w], seg, s_mark, s_trap.regs[FP]);
        expect("interrupts", writes[w], seg, pad != 4, s_trap.count);
        if (s_trap.count && s_trap.epc == at(seg, read)) onRead++;
        if (s_trap.count && s_trap.epc == at(seg, write)) onWrite++;
    }
    ramsyscall_printf("  interrupts taken on the read %d, on the write %d\n", onRead, onWrite);
    cester_assert_uint_eq(0, s_bad);
    cester_assert_uint_eq(72, onRead);
    cester_assert_uint_eq(24, onWrite);
)

// There is no code in KSEG2: fetching from it is a bus error, with EPC at the
// target. That includes the cache control register and the words around it,
// which can be read as data.
CESTER_MAYBE_TEST(no_code_in_kseg2, opcodes,
    static const uint32_t targets[9] = {0xc0000000, 0xc0001000, 0xd0000000, 0xffff0000, 0xfffe0200,
                                        0xfffe0000, 0xfffe0010, 0xfffe0100, 0xfffe0130};
    for (unsigned s = 0; s < 2; s++) for (unsigned i = 0; i < 9; i++) {
        begin();
        s_trap.in[0] = targets[i];
        op(OP_JR(A0));
        op(OP_NOP);
        retBy(RA);
        run(s_segs[s]);
        expect("exception", targets[i], s_segs[s], IBE, exc());
        expect("EPC", targets[i], s_segs[s], targets[i], s_trap.epc);
    }
    cester_assert_uint_eq(0, s_bad);
    cester_assert_uint_eq(36, s_checked);
)

// Cop0 registers 16-31 don't exist. Reading them raises no exception, and leaves
// the destination register as it was. That is easy to mistake for a value read,
// so each read is done twice, over different old contents, and with a register
// that does exist read into the same destination before it.
CESTER_MAYBE_TEST(cop0_registers_16_to_31, opcodes,
    static const uint32_t values[2] = {0x1111aaaa, 0xeeee5555};
    for (unsigned s = 0; s < 2; s++) for (unsigned v = 0; v < 2; v++) for (unsigned reg = 16; reg < 32; reg++) {
        uint32_t opcode = OP_MFC0(V1, reg);
        begin();
        s_trap.in[0] = values[v];
        s_trap.in[1] = 0x00a0b0c0;
        op(OP_MTC0(A1, reg));
        op(OP_MTC0(A1, 11));
        op(OP_MOVE(V1, A0));
        op(opcode);
        nops(2);
        op(OP_MFC0(A2, 11));
        op(OP_NOP);
        op(OP_MFC0(A2, reg));
        op(OP_NOP);
        op(OP_MFC0(A3, 11));
        op(OP_NOP);
        retBy(RA);
        run(s_segs[s]);
        expect("exception", opcode, s_segs[s], NONE, exc());
        expect("rt", opcode, s_segs[s], values[v], s_trap.regs[V1]);
        expect("rt after a valid read", opcode, s_segs[s], 0x00a0b0c0, s_trap.regs[A2]);
        expect("cop0r11", opcode, s_segs[s], 0x00a0b0c0, s_trap.regs[A3]);
    }
    cester_assert_uint_eq(0, s_bad);
    cester_assert_uint_eq(2 * 2 * 16 * 4, s_checked);
)

// With bit 12 or 13 of DCIC set, the CPU's own stores are thrown away, in RAM,
// scratchpad and I/O registers alike. SWC2 still stores, and loads and jumps
// work as always. Bits 14 and 15 don't do that.
CESTER_MAYBE_TEST(dcic_bits_12_13_drop_stores, opcodes,
    static const uint32_t dcic[7] = {0x0000, 0x1000, 0x2000, 0x3000, 0x4000, 0x8000, 0x00803000};
    static const uint8_t stores[6] = {0x2b, 0x29, 0x28, 0x2a, 0x2e, 0x3a};  // sw, sh, sb, swl, swr, swc2
    static const uint32_t stored[6] = {0xaabbccdd, 0x1122ccdd, 0x112233dd, 0x112233aa, 0xaabbccdd, 0xaabbccdd};
    static uint32_t ram[2];
    const uint32_t addresses[4] = {ALIAS(ram, KSEG1), ALIAS(ram, KSEG0), 0x1f800010, 0xbf8010f0};
    for (unsigned s = 0; s < 2; s++) for (unsigned d = 0; d < 7; d++) for (unsigned a = 0; a < 4; a++) for (unsigned o = 0; o < 6; o++) {
        if (a == 3 && o != 0 && o != 5) continue;
        volatile uint32_t * p = (volatile uint32_t *)addresses[a];
        uint32_t old = *p;
        uint32_t opcode = OP_I(stores[o], A0, o == 5 ? 22 : A1, 0);
        *p = 0x11223344;
        (void)*p;
        begin();
        s_trap.in[0] = addresses[a];
        s_trap.in[1] = 0xaabbccdd;
        s_trap.in[2] = dcic[d];
        s_trap.in[3] = at(s_segs[s], 30);
        op(OP_MOVE(T9, RA));
        op(OP_MTC2(A1, 22));
        nops(3);
        op(OP_MTC0(A2, 7));
        nops(3);
        op(opcode);
        op(OP_LW(V0, 0, A0));
        op(OP_ADDIU(V1, 0, 0));
        op(OP_JR(A3));
        op(OP_NOP);
        while (s_n < 30) op(OP_NOP);
        op(OP_ADDIU(V1, V1, 1));
        op(OP_MTC0(0, 7));
        nops(3);
        retBy(T9);
        run(s_segs[s]);
        uint32_t now = *p;
        *p = old;
        uint32_t want = (dcic[d] & 0x3000) && o != 5 ? 0x11223344 : stored[o];
        expect("exception", opcode, dcic[d], NONE, exc());
        expect("jump", opcode, dcic[d], 1, s_trap.regs[V1]);
        expect("memory", opcode, dcic[d], want, now);
        expect("load", opcode, dcic[d], want, s_trap.regs[V0]);
    }
    cester_assert_uint_eq(0, s_bad);
    cester_assert_uint_eq(2 * 7 * (3 * 6 + 2) * 4, s_checked);
)
