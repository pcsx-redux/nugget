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
#include "exotic/cester.h"
#include "frag.h"

// clang-format off

// What cop0 holds after an exception, and what raises one: bus errors, the
// scratchpad as code, misaligned jumps, the TLB opcodes, a cop2 opcode right
// after SR.CU2 changes, and the debug unit's execution and trace breaks.
//
// Every fragment runs uncached (KSEG1) and from the i-cache (KSEG0), where the
// answer can differ. Each mismatch prints a line; the tests assert there are none.

CESTER_BODY(
    static const uint32_t s_segs[2] = {KSEG1, KSEG0};
    static uint32_t s_ops[FRAG_WORDS];
    static unsigned s_n;
    static unsigned s_bad;
    static volatile uint32_t s_data[2];

    static void op(uint32_t o) { s_ops[s_n++] = o; }
    static void nops(unsigned n) { while (n--) op(OP_NOP); }
    static void ret() { op(OP_JR(RA)); op(OP_NOP); }
    static uint32_t at(uint32_t seg, unsigned index) { return ALIAS(s_code + index, seg); }

    static void begin() {
        fragInit();
        trapClear();
        s_n = 0;
    }
    // A second pass finds the fragment in the i-cache.
    static void run(uint32_t seg) {
        fragLoad(s_ops, s_n);
        trapRun(ALIAS(s_code, seg), seg == KSEG1 ? 1 : 2);
    }
    static unsigned exc() { return s_trap.count ? excCode() : NONE; }
    static void expect(const char * what, uint32_t arm, uint32_t seg, uint32_t want, uint32_t got) {
        if (want == got) return;
        s_bad++;
        ramsyscall_printf("  %s arm=%x seg=%08x: expected %08x, got %08x\n", what, arm, seg, want, got);
    }
)

CESTER_BEFORE_EACH(exception_state, testname, testindex,
    s_bad = 0;
)

// A bus error is reported late: EPC is the instruction after the access when
// running uncached, the one after that from the i-cache. For stores as well.
CESTER_MAYBE_TEST(dbe_epc, exception_state,
    for (unsigned s = 0; s < 2; s++) for (unsigned arm = 0; arm < 8; arm++) {
        unsigned access = 4 + (arm & 3);
        begin();
        s_trap.in[0] = BAD_ADDR;
        s_warmA0 = (uint32_t)s_data;
        nops(access);
        op(arm & 4 ? OP_SW(0, 0, A0) : OP_LW(V0, 0, A0));
        nops(8);
        ret();
        run(s_segs[s]);
        expect("exc", arm, s_segs[s], DBE, exc());
        expect("BD", arm, s_segs[s], 0, s_trap.cause >> 31);
        expect("EPC", arm, s_segs[s], at(s_segs[s], access + 1 + s), s_trap.epc);
    }
    cester_assert_uint_eq(0, s_bad);
)

// After a bus error Cause.CE holds bits 27-26 of the opcode after the one EPC
// points to, whatever an earlier exception left there. The opcodes around that
// one don't matter.
CESTER_MAYBE_TEST(dbe_cause_ce, exception_state,
    static const uint32_t next[8] = {OP_NOP, OP_ORI(0, 0, 0), OP_XORI(0, 0, 0), OP_LUI(0, 0),
                                     0x30000000u, OP_ADDIU(0, 0, 0), 0x28000000u, 0x2c000000u};
    for (unsigned s = 0; s < 2; s++) for (unsigned arm = 0; arm < 8; arm++) {
        // cop3 or cop1 with every CUx clear leaves CE = 3 or 1 behind
        unsigned before = (arm & 3) == 3 ? 1 : 3;
        begin();
        s_trap.sr &= 0x0fffffffu;
        op(before == 3 ? 0x4c080000u : 0x44080000u);
        nops(4);
        ret();
        run(KSEG1);
        expect("CE before", arm, s_segs[s], before, causeCE());

        begin();
        s_trap.in[0] = BAD_ADDR;
        s_warmA0 = (uint32_t)s_data;
        nops(4);
        op(OP_LW(V0, 0, A0));
        for (unsigned i = 1; i < 7; i++) op(i == 2 + s ? next[arm] : next[~arm & 3]);
        ret();
        run(s_segs[s]);
        expect("exc", arm, s_segs[s], DBE, exc());
        expect("CE", arm, s_segs[s], arm & 3, causeCE());
    }
    cester_assert_uint_eq(0, s_bad);
)

// For the other exceptions CE is bits 27-26 of the opcode at EPC.
CESTER_MAYBE_TEST(other_cause_ce, exception_state,
    static const struct { uint32_t op, exc, ce; } arms[] = {
        {OP_SYSCALL, SYS, 0}, {OP_LW(V0, 1, A0), ADEL, 3}, {0xfc000000u, RI, 3}, {0x74000000u, RI, 1}};
    for (unsigned s = 0; s < 2; s++) for (unsigned arm = 0; arm < 4; arm++) {
        begin();
        s_trap.in[0] = (uint32_t)s_data;
        nops(4);
        op(arms[arm].op);
        op(OP_XORI(0, 0, 0));
        nops(4);
        ret();
        run(s_segs[s]);
        expect("exc", arm, s_segs[s], arms[arm].exc, exc());
        expect("EPC", arm, s_segs[s], at(s_segs[s], 4), s_trap.epc);
        expect("CE", arm, s_segs[s], arms[arm].ce, causeCE());
    }
    cester_assert_uint_eq(0, s_bad);
)

// In the delay slot of a taken branch or jump the same lateness puts EPC at
// the branch target, or one further from the i-cache, with BD clear: nothing
// in cop0 leads back to the access.
CESTER_MAYBE_TEST(dbe_in_delay_slot, exception_state,
    for (unsigned s = 0; s < 2; s++) for (unsigned arm = 0; arm < 4; arm++) {
        begin();
        s_trap.in[0] = BAD_ADDR;
        s_trap.in[1] = at(s_segs[s], 16);
        s_warmA0 = (uint32_t)s_data;
        nops(4);
        // branch at 4, slot at 5, target at 16; the last arm is not taken
        op(arm == 2 ? OP_JR(A1) : arm == 3 ? OP_BNE(0, 0, 11) : OP_BEQ(0, 0, 11));
        op(arm == 1 ? OP_SW(0, 0, A0) : OP_LW(V0, 0, A0));
        nops(16);
        ret();
        run(s_segs[s]);
        expect("exc", arm, s_segs[s], DBE, exc());
        expect("BD", arm, s_segs[s], 0, s_trap.cause >> 31);
        expect("EPC", arm, s_segs[s], at(s_segs[s], (arm == 3 ? 6 : 16) + s), s_trap.epc);
    }
    cester_assert_uint_eq(0, s_bad);
)

// Jumping to the scratchpad is a bus error on the first fetch, through both of
// its addresses and with SR.SwC set as well. The same words run from RAM.
CESTER_MAYBE_TEST(scratchpad_not_executable, exception_state,
    volatile uint32_t * spad = (volatile uint32_t *)0x1f800000u;
    static const uint32_t body[3] = {OP_ADDIU(V0, 0, 7), OP_JR(RA), OP_NOP};
    uint32_t saved[3];
    for (unsigned i = 0; i < 3; i++) saved[i] = spad[i];
    for (unsigned arm = 0; arm < 8; arm++) {
        unsigned ram = arm & 2;
        begin();
        s_trap.in[0] = s_trap.sr | (arm & 4 ? 0x00020000u : 0);
        s_trap.in[1] = ram ? at(s_segs[arm & 1], 32) : arm & 1 ? 0x9f800000u : 0x1f800000u;
        s_trap.in[2] = s_trap.sr;
        op(OP_MOVE(T9, RA));
        op(OP_MTC0(A0, 12));
        nops(4);
        op(OP_JALR(RA, A1));
        nops(1);
        op(OP_MTC0(A2, 12));
        nops(4);
        op(OP_JR(T9));
        while (s_n < 32) nops(1);
        for (unsigned i = 0; i < 3; i++) {
            op(body[i]);
            spad[i] = body[i];
        }
        run(KSEG1);
        expect("exc", arm, KSEG1, ram ? NONE : IBE, exc());
        if (ram) expect("v0", arm, KSEG1, 7, s_trap.regs[V0]);
        else expect("EPC", arm, KSEG1, s_trap.in[1], s_trap.epc);
    }
    for (unsigned i = 0; i < 3; i++) spad[i] = saved[i];
    cester_assert_uint_eq(0, s_bad);
)

// The opcode after a load sees the old value of the register, but an exception
// taken on that opcode does not cancel the load: the handler's first
// instruction already finds the new one. mfc0, mfc2 and cfc2 are the same.
CESTER_TEST(load_completes_before_handler, exception_state,
    static const uint32_t load[4] = {OP_LW(T0, 0, A0), OP_MFC0(T0, 3), OP_MFC2(T0, 24), OP_CFC2(T0, 5)};
    s_data[0] = NEW;
    for (unsigned s = 0; s < 2; s++) for (unsigned arm = 0; arm < 8; arm++) {
        begin();
        s_trap.t0 = OLD;
        s_trap.in[0] = (uint32_t)s_data;
        s_trap.in[1] = NEW;
        op(OP_MTC0(A1, 3));
        op(OP_MTC2(A1, 24));
        op(OP_CTC2(A1, 5));
        nops(6);
        op(load[arm & 3]);
        op(arm & 4 ? OP_SYSCALL : OP_MOVE(V0, T0));
        nops(4);
        ret();
        run(s_segs[s]);
        expect("exc", arm, s_segs[s], arm & 4 ? SYS : NONE, exc());
        if (arm & 4) expect("in handler", arm, s_segs[s], NEW, s_trap.first);
        else expect("no exception", arm, s_segs[s], OLD, s_trap.regs[V0]);
    }
    cester_assert_uint_eq(0, s_bad);
)

// So an interrupt between a load and its use changes the result: the opcode
// is run again on return, and reads the new value.
CESTER_MAYBE_TEST(interrupt_between_load_and_use, exception_state,
    s_data[0] = NEW;
    for (unsigned s = 0; s < 2; s++) for (unsigned arm = 0; arm < 2; arm++) {
        begin();
        s_trap.t0 = OLD;
        s_trap.resume = 1;
        s_trap.in[0] = (uint32_t)s_data;
        s_trap.in[1] = arm ? 0x100 : 0;
        s_trap.in[2] = s_trap.sr | 0x101;
        op(OP_MTC0(A1, 13));
        nops(4);
        // the pending software interrupt is taken one opcode after this one
        op(OP_MTC0(A2, 12));
        op(OP_LW(T0, 0, A0));
        op(OP_MOVE(V0, T0));
        nops(8);
        ret();
        run(s_segs[s]);
        expect("interrupts", arm, s_segs[s], arm, s_trap.count);
        if (arm) expect("EPC", arm, s_segs[s], at(s_segs[s], 7), s_trap.epc);
        expect("use", arm, s_segs[s], arm ? NEW : OLD, s_trap.regs[V0]);
    }
    cester_assert_uint_eq(0, s_bad);
)

// A change of SR.CU2 counts from the third opcode after the mtc0, both ways.
// It is opcodes, not cycles: uncached ones and a slow load count for one each.
CESTER_MAYBE_TEST(cu2_change_delay, exception_state,
    static const uint32_t cop2[4] = {OP_MFC2(V0, 24), OP_MTC2(0, 24), 0x4aa00428u, 0xc8000000u | (A2 << 21) | (24 << 16)};
    for (unsigned s = 0; s < 2; s++) for (unsigned arm = 0; arm < 64; arm++) {
        unsigned gap = arm & 3;
        unsigned enable = (arm >> 2) & 1;
        unsigned slow = (arm >> 3) & 1;
        begin();
        s_trap.in[enable ? 1 : 0] = s_trap.sr;
        s_trap.in[enable ? 0 : 1] = s_trap.sr & ~0x40000000u;
        s_trap.in[2] = (uint32_t)s_data;
        s_trap.in[3] = 0x1f801070u;
        op(OP_MTC0(A0, 12));
        nops(8);
        op(OP_MTC0(A1, 12));
        for (unsigned i = 0; i < gap; i++) op(slow ? OP_LW(T1, 0, A3) : OP_NOP);
        op(cop2[arm >> 4]);
        nops(6);
        ret();
        run(s_segs[s]);
        unsigned usable = gap >= 2 ? enable : !enable;
        expect("exc", arm, s_segs[s], usable ? NONE : CPU, exc());
        if (!usable) expect("CE", arm, s_segs[s], 2, causeCE());
    }
    cester_assert_uint_eq(0, s_bad);
)

// There is no TLB: its opcodes are reserved instructions, whether or not CU0
// is set. rfe, encoded next to them, is not.
CESTER_MAYBE_TEST(tlb_opcodes_reserved, exception_state,
    static const uint32_t ops[5] = {0x42000001u, 0x42000002u, 0x42000006u, 0x42000008u, 0x42000010u};
    for (unsigned arm = 0; arm < 10; arm++) {
        begin();
        if (arm >= 5) s_trap.sr &= ~0x10000000u;
        nops(4);
        op(ops[arm % 5]);
        nops(4);
        ret();
        run(KSEG1);
        expect("exc", arm, KSEG1, arm % 5 == 4 ? NONE : RI, exc());
        if (arm % 5 != 4) expect("EPC", arm, KSEG1, at(KSEG1, 4), s_trap.epc);
    }
    cester_assert_uint_eq(0, s_bad);
)

// jr and jalr to an address that is not word aligned complete, delay slot and
// link included; the address error is on the target's fetch.
CESTER_MAYBE_TEST(misaligned_jump_target, exception_state,
    for (unsigned s = 0; s < 2; s++) for (unsigned arm = 0; arm < 8; arm++) {
        uint32_t target = at(s_segs[s], 12) + (arm & 3);
        begin();
        s_trap.in[0] = target;
        op(OP_MOVE(T9, RA));
        nops(1);
        op(arm & 4 ? OP_JALR(RA, A0) : OP_JR(A0));
        op(OP_ADDIU(V1, 0, 5));
        nops(8);
        op(OP_JR(T9));
        run(s_segs[s]);
        expect("exc", arm, s_segs[s], arm & 3 ? ADEL : NONE, exc());
        expect("slot", arm, s_segs[s], 5, s_trap.regs[V1]);
        if (arm & 4) expect("ra", arm, s_segs[s], at(s_segs[s], 4), s_trap.regs[RA]);
        if (!(arm & 3)) continue;
        expect("EPC", arm, s_segs[s], target, s_trap.epc);
        expect("BadVaddr", arm, s_segs[s], target, s_trap.badv);
        expect("BD", arm, s_segs[s], 0, s_trap.cause >> 31);
    }
    cester_assert_uint_eq(0, s_bad);
)

CESTER_BODY(
    // Three addius at 9, 10 and 11 add up in v0, so v0 says how far it got.
    static void bpcRun(uint32_t seg, uint32_t dcic, uint32_t bpc, uint32_t mask) {
        begin();
        s_trap.in[0] = dcic;
        s_trap.in[1] = bpc;
        s_trap.in[2] = mask;
        op(OP_MTC0(A2, 11));
        op(OP_MTC0(A1, 3));
        op(OP_MTC0(A0, 7));
        nops(6);
        op(OP_ADDIU(V0, 0, 1));
        op(OP_ADDIU(V0, V0, 2));
        op(OP_ADDIU(V0, V0, 4));
        nops(4);
        op(OP_MFC0(V1, 7));
        op(OP_NOP);
        op(OP_MTC0(0, 7));
        nops(3);
        ret();
        run(seg);
    }
)

// An execution breakpoint goes to 80000040h with ExcCode 9, DCIC.DB and PC
// set, and EPC at the instruction, which has not run. It needs DE, PCE and TR,
// and ((PC XOR BPC) AND BPCM) = 0. With TR clear only the status bits are set.
CESTER_MAYBE_TEST(bpc_break, exception_state,
    const uint32_t all = DCIC_DE | DCIC_PCE | DCIC_KD | DCIC_UD | DCIC_TR;
    for (unsigned s = 0; s < 2; s++) for (unsigned arm = 0; arm < 9; arm++) {
        fragInit();
        uint32_t target = at(s_segs[s], 10);
        uint32_t dcic = all;
        uint32_t bpc = target;
        uint32_t mask = 0xffffffffu;
        unsigned hit = 10;
        switch (arm) {
            case 1: dcic &= ~DCIC_PCE; hit = 0; break;
            case 2: dcic &= ~DCIC_DE; hit = 0; break;
            case 3: dcic &= ~DCIC_TR; hit = 0; break;
            case 4: bpc = at(s_segs[s], 60); hit = 0; break;
            case 5: bpc ^= 0x80000000u; hit = 0; break;
            case 6: bpc ^= 0x80000000u; mask = 0x1fffffffu; break;
            case 7: mask = 0xfffffff0u; hit = 8; break;
            case 8: bpc |= 2; mask = 0xfffffffcu; break;
        }
        bpcRun(s_segs[s], dcic, bpc, mask);
        expect("exc", arm, s_segs[s], hit ? BP : NONE, exc());
        if (hit) {
            expect("vector", arm, s_segs[s], 0x40, s_trap.vector);
            expect("EPC", arm, s_segs[s], at(s_segs[s], hit), s_trap.epc);
            expect("DCIC", arm, s_segs[s], dcic | 3, s_trap.dcic);
            if (hit == 10) expect("v0", arm, s_segs[s], 1, s_trap.regs[V0]);
        } else {
            expect("v0", arm, s_segs[s], 7, s_trap.regs[V0]);
            expect("DCIC", arm, s_segs[s], arm == 3 ? dcic | 3 : dcic, s_trap.regs[V1]);
        }
    }
    cester_assert_uint_eq(0, s_bad);
)

// For code running in kernel mode the address picks the enable bit: UD for a
// KUSEG PC, KD for a KSEG0 or KSEG1 one.
CESTER_TEST(bpc_kd_ud, exception_state,
    static const uint32_t segs[3] = {KUSEG, KSEG0, KSEG1};
    for (unsigned arm = 0; arm < 6; arm++) {
        uint32_t seg = segs[arm % 3];
        unsigned kd = arm / 3;
        fragInit();
        bpcRun(seg, DCIC_DE | DCIC_PCE | DCIC_TR | (kd ? DCIC_KD : DCIC_UD), at(seg, 10), 0xffffffffu);
        expect("exc", arm, seg, kd == (seg != KUSEG) ? BP : NONE, exc());
    }
    cester_assert_uint_eq(0, s_bad);
)

// The trace break stops at any branch or jump, taken or not, before it runs.
CESTER_MAYBE_TEST(trace_break, exception_state,
    const uint32_t all = DCIC_DE | DCIC_TE | DCIC_KD | DCIC_UD | DCIC_TR;
    for (unsigned s = 0; s < 2; s++) for (unsigned arm = 0; arm < 7; arm++) {
        uint32_t dcic = arm == 5 ? all & ~DCIC_TE : arm == 6 ? all & ~DCIC_TR : all;
        begin();
        s_trap.in[0] = dcic;
        s_trap.in[1] = at(s_segs[s], 20);
        op(OP_MOVE(T9, RA));
        op(OP_MTC0(A0, 7));
        nops(10);
        op(arm == 1 ? OP_BNE(0, 0, 7) : arm == 2 ? OP_JR(A1) : arm == 3 ? OP_JALR(RA, A1) : arm == 4 ? OP_NOP : OP_BEQ(0, 0, 7));
        nops(7);
        op(OP_MFC0(V1, 7));
        op(OP_NOP);
        op(OP_MTC0(0, 7));
        nops(3);
        op(OP_JR(T9));
        run(s_segs[s]);
        expect("exc", arm, s_segs[s], arm < 4 ? BP : NONE, exc());
        if (arm < 4) {
            expect("vector", arm, s_segs[s], 0x40, s_trap.vector);
            expect("EPC", arm, s_segs[s], at(s_segs[s], 12), s_trap.epc);
            expect("DCIC", arm, s_segs[s], dcic | 0x21, s_trap.dcic);
        } else {
            expect("DCIC", arm, s_segs[s], arm == 6 ? dcic | 0x21 : dcic, s_trap.regs[V1]);
        }
    }
    cester_assert_uint_eq(0, s_bad);
)
