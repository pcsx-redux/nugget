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
// answer can differ. Two other exceptions come right before each one, so that
// CE, BD and BadVaddr hold known wrong values when it is raised. Each mismatch
// prints a line; the tests assert there are none.

CESTER_BODY(
    static const uint32_t s_segs[2] = {KSEG1, KSEG0};
    static uint32_t s_ops[FRAG_WORDS];
    static unsigned s_n;
    static unsigned s_bad;
    static volatile uint32_t s_data[2];

    static void op(uint32_t o) { s_ops[s_n++] = o; }
    static void nops(unsigned n) { while (n--) op(OP_NOP); }
    // The end of a fragment. fp tells a fragment that came to its end from one
    // that never ran.
    static uint32_t s_mark;
    static void retBy(unsigned reg) { op(OP_JR(reg)); op(OP_ADDIU(FP, 0, s_mark)); }
    static void ret() { retBy(RA); }
    static uint32_t at(uint32_t seg, unsigned index) { return ALIAS(s_code + index, seg); }

    static void begin() {
        fragInit();
        trapClear();
        s_n = 0;
        s_mark = (s_mark & 0xfff) + 0x1001;
    }
    static void expect(const char * what, uint32_t arm, uint32_t seg, uint32_t want, uint32_t got) {
        if (want == got) return;
        s_bad++;
        ramsyscall_printf("  %s arm=%x seg=%08x: expected %08x, got %08x\n", what, arm, seg, want, got);
    }
    static void runPasses(uint32_t seg, unsigned passes) {
        fragLoad(s_ops, s_n);
        trapRun(ALIAS(s_code, seg), passes);
        expect("state before", 0, seg, 0, s_beforeBad);
    }
    // A second pass finds the fragment in the i-cache.
    static void run(uint32_t seg) { runPasses(seg, seg == KSEG1 ? 1 : 2); }
    enum { UNCACHED, WARM, COLD, MODES };
    static uint32_t modeSeg(unsigned mode) { return mode == UNCACHED ? KSEG1 : KSEG0; }
    static void runMode(unsigned mode) { runPasses(modeSeg(mode), mode == WARM ? 2 : 1); }
    static unsigned exc() { return s_trap.count ? excCode() : s_trap.regs[FP] == s_mark ? NONE : LOST; }
    // BD, BT and CE
    static unsigned causeTop() { return s_trap.cause >> 28; }

    // NOP, ORI, XORI and LUI: bits 27-26 are the index, and they do nothing
    static const uint32_t s_ce[4] = {OP_NOP, OP_ORI(0, 0, 0), OP_XORI(0, 0, 0), OP_LUI(0, 0)};
)

CESTER_BEFORE_EACH(exception_state, testname, testindex,
    s_bad = 0;
)

// A bus error is reported late, for loads and stores alike. Uncached, EPC is
// the instruction after the access. From the i-cache it is one further, unless
// that is the slot of a branch: then EPC is the branch, with BD set. When the
// code still has to be fetched, EPC depends on where in the cache line the
// access is, and can be the access itself. BadVaddr is not written.
CESTER_MAYBE_TEST(dbe_epc, exception_state,
    static const char * const names[7] = {"no branch", "beq at +1", "bne at +1", "jr at +1", "beq at +2", "bne at +2", "beq at +3"};
    static const char * const modes[3] = {"uncached", "warm", "cold"};
    static const uint8_t branchAt[7] = {0, 1, 1, 1, 2, 2, 3};
    // High digit: EPC, in words from the access. Low digit: Cause bits 31-28.
    // Uncached, warm, then cold with the access at word 0 to 3 of its line.
    // The beq and the jr are taken, the bne is not.
    static const uint8_t want[7][6] = {
        {0x12, 0x23, 0x23, 0x12, 0x41, 0x30},
        {0x12, 0x1c, 0x00, 0x12, 0x00, 0x00},
        {0x12, 0x1b, 0x1b, 0x12, 0x41, 0x30},
        {0x12, 0x1c, 0x00, 0x12, 0x00, 0x00},
        {0x10, 0x23, 0x23, 0x10, 0x10, 0x10},
        {0x11, 0x23, 0x23, 0x11, 0x41, 0x28},
        {0x12, 0x20, 0x20, 0x12, 0x20, 0x30}};
    for (unsigned store = 0; store < 2; store++) for (unsigned b = 0; b < 7; b++)
    for (unsigned mode = 0; mode < MODES; mode++) for (unsigned pad = 0; pad < 4; pad++) {
        unsigned access = 4 + pad;
        unsigned w = want[b][mode == COLD ? 2 + pad : mode];
        uint32_t seg = modeSeg(mode);
        uint32_t arm = (store << 12) | (b << 8) | (mode << 4) | pad;
        begin();
        s_before.bd = !(w & 8);
        s_before.ce = (w & 3) == 1 ? 3 : 1;
        s_trap.in[0] = BAD_ADDR;
        s_trap.in[1] = at(seg, access + 12);
        s_warmA0 = (uint32_t)s_data;
        nops(access);
        op(store ? OP_SW(0, 0, A0) : OP_LW(V0, 0, A0));
        for (unsigned i = 1; i < 24; i++) {
            if (i != branchAt[b]) op(s_ce[i & 3]);
            else if (b == 3) op(OP_JR(A1));
            else op(b == 2 || b == 5 ? OP_BNE(0, 0, 11 - i) : OP_BEQ(0, 0, 11 - i));
        }
        ret();
        runMode(mode);
        ramsyscall_printf("  %s, %s, %s, word %d: access=%08x EPC=%08x CAUSE=%08x BadVaddr=%08x\n", store ? "sw" : "lw", names[b], modes[mode], pad, at(seg, access), s_trap.epc, s_trap.cause, s_trap.badv);
        expect("exc", arm, seg, DBE, exc());
        expect("EPC", arm, seg, at(seg, access + (w >> 4)), s_trap.epc);
        expect("BD, BT, CE", arm, seg, w & 15, causeTop());
        expect("BadVaddr", arm, seg, BADV_BEFORE, s_trap.badv);
    }
    cester_assert_uint_eq(0, s_bad);
)

// After a bus error Cause.CE holds bits 27-26 of the opcode after the one EPC
// points to, whatever an earlier exception left there. The opcodes around that
// one don't matter.
CESTER_MAYBE_TEST(dbe_cause_ce, exception_state,
    static const uint32_t next[8] = {OP_NOP, OP_ORI(0, 0, 0), OP_XORI(0, 0, 0), OP_LUI(0, 0),
                                     0x30000000u, OP_ADDIU(0, 0, 0), 0x28000000u, 0x2c000000u};
    for (unsigned s = 0; s < 2; s++) for (unsigned arm = 0; arm < 8; arm++) for (unsigned before = 1; before < 4; before++) {
        if (before == (arm & 3)) continue;
        begin();
        s_before.ce = before;
        s_trap.in[0] = BAD_ADDR;
        s_warmA0 = (uint32_t)s_data;
        nops(4);
        op(OP_LW(V0, 0, A0));
        for (unsigned i = 1; i < 7; i++) op(i == 2 + s ? next[arm] : next[~arm & 3]);
        ret();
        run(s_segs[s]);
        expect("exc", arm, s_segs[s], DBE, exc());
        expect("EPC", arm, s_segs[s], at(s_segs[s], 5 + s), s_trap.epc);
        expect("CE", arm, s_segs[s], arm & 3, causeCE());
    }
    cester_assert_uint_eq(0, s_bad);
)

// The exceptions an opcode raises leave bits 27-26 of that opcode in CE, and so
// does an interrupt, with the opcode it was taken on. In a delay slot that is
// the opcode in the slot, though EPC is the branch. The branch, the opcodes
// after the slot and the CE from before all have other values here.
CESTER_MAYBE_TEST(other_cause_ce, exception_state,
    static const struct { uint32_t op, exc; } arms[] = {
        {OP_MFC0(V0, 13), NONE},  // reads CE itself
        {OP_SYSCALL, SYS}, {OP_BREAK, BP},
        {OP_LW(V0, 1, A0), ADEL}, {OP_I(0x21, A0, V0, 1), ADEL},              // lw, lh
        {OP_SW(V0, 1, A0), ADES}, {OP_I(0x29, A0, V0, 1), ADES},              // sw, sh
        {0x00a51020u, OV}, {0x00c51022u, OV}, {OP_I(0x08, A1, V0, 1), OV},    // add, sub, addi
        {0xfc000000u, RI}, {0x74000000u, RI}, {0x78000000u, RI}, {0x50000000u, RI}, {0x00000001u, RI},
        {OP_COP(1), CPU}, {OP_COP(2), CPU}, {OP_COP(3), CPU},
        {OP_NOP, INT}, {OP_ORI(0, 0, 0), INT}, {OP_XORI(0, 0, 0), INT}, {OP_LUI(0, 0), INT}};
    // beq, bne, blez, bgtz, all taken; bits 27-26 are the index
    static const uint32_t branches[4] = {OP_BEQ(0, 0, 8), OP_BNE(A1, 0, 8), OP_I(0x06, 0, 0, 8), OP_I(0x07, A1, 0, 8)};
    for (unsigned mode = 0; mode < MODES; mode++) for (unsigned a = 0; a < sizeof(arms) / sizeof(arms[0]); a++)
    for (unsigned b = 0; b < 5; b++) for (unsigned before = 1; before < 4; before++) {
        unsigned slot = b < 4;
        unsigned ce = (arms[a].op >> 26) & 3;
        uint32_t seg = modeSeg(mode);
        uint32_t arm = (a << 12) | (b << 8) | (mode << 4) | before;
        if (before == ce || before == b) continue;
        unsigned after = 0;
        while (after == ce || after == b || after == before) after++;
        begin();
        s_before.ce = before;
        s_before.bd = !slot;
        s_trap.sr &= ~0x40000000u;
        s_trap.in[0] = (uint32_t)s_data;
        s_trap.in[1] = 0x7fffffffu;
        s_trap.in[2] = arms[a].exc == INT ? s_trap.sr | 0x101 : 0x80000000u;
        s_trap.in[3] = 0x100;
        op(arms[a].exc == INT ? OP_MTC0(A3, 13) : OP_NOP);
        nops(4);
        // the pending software interrupt is taken one opcode after the next one
        op(arms[a].exc == INT ? OP_MTC0(A2, 12) : OP_NOP);
        op(slot ? branches[b] : OP_NOP);
        op(arms[a].op);
        for (unsigned i = 0; i < 12; i++) op(s_ce[after]);
        ret();
        runMode(mode);
        expect("exc", arm, seg, arms[a].exc, exc());
        if (arms[a].exc == NONE) {
            expect("CE read", arm, seg, before, (s_trap.regs[V0] >> 28) & 3);
            continue;
        }
        expect("EPC", arm, seg, at(seg, slot ? 6 : 7), s_trap.epc);
        expect("BD, BT, CE", arm, seg, (slot ? 0xc : 0) | ce, causeTop());
        expect("BadVaddr", arm, seg, arms[a].exc == ADEL || arms[a].exc == ADES ? (uint32_t)s_data + 1 : BADV_BEFORE, s_trap.badv);
    }
    cester_assert_uint_eq(0, s_bad);
)

// Cause.BT says whether the branch that owns the slot was taken, as it was when
// the branch ran: a link, or a load that lands in the slot, doesn't count. A
// branch can sit in the slot of another one, taken or not, and then the slot
// is its own.
CESTER_MAYBE_TEST(branch_taken_bit, exception_state,
    enum { LINK = 1, LOAD = 2, CU0 = 4 };
    static const struct { uint32_t branch, second; unsigned want, how; } arms[] = {
        {OP_BEQ(0, 0, 6), 0, 0xc, 0}, {OP_BNE(0, 0, 6), 0, 0x8, 0},
        {OP_J, 0, 0xc, 0}, {OP_JR(A1), 0, 0xc, 0},
        // bltzal and bgezal of ra, which is 1 before the link
        {OP_I(1, RA, 16, 6), 0, 0x8, LINK}, {OP_I(1, RA, 17, 6), 0, 0xc, LINK},
        // t0 is 0, with a load of 1 on its way
        {OP_BEQ(T0, 0, 6), 0, 0xc, LOAD}, {OP_BNE(T0, 0, 6), 0, 0x8, LOAD},
        // bc0f and bc0t: the condition of cop0 reads as false
        {0x41000006u, 0, 0xc, CU0}, {0x41010006u, 0, 0x8, CU0},
        {OP_BEQ(0, 0, 6), OP_BEQ(0, 0, 4), 0xc, 0}, {OP_BEQ(0, 0, 6), OP_BNE(0, 0, 4), 0x8, 0},
        {OP_BNE(0, 0, 6), OP_BEQ(0, 0, 4), 0xc, 0}, {OP_BNE(0, 0, 6), OP_BNE(0, 0, 4), 0x8, 0}};
    s_data[0] = 1;
    for (unsigned s = 0; s < 2; s++) for (unsigned arm = 0; arm < sizeof(arms) / sizeof(arms[0]); arm++) {
        uint32_t seg = s_segs[s];
        begin();
        s_before.bd = !(arms[arm].want & 4);
        s_trap.t0 = 0;
        s_trap.in[0] = (uint32_t)s_data;
        s_trap.in[1] = at(seg, 12);
        if (arms[arm].how == CU0) s_trap.sr |= 0x10000000;
        nops(3);
        op(arms[arm].how == LINK ? OP_ADDIU(RA, 0, 1) : OP_NOP);
        op(arms[arm].how == LOAD ? OP_LW(T0, 0, A0) : OP_NOP);
        // word 5, with its slot at 6 and its target at 12
        op(arms[arm].branch == OP_J ? OP_J | ((at(seg, 12) >> 2) & 0x3ffffff) : arms[arm].branch);
        op(arms[arm].second ? arms[arm].second : OP_SYSCALL);
        op(OP_SYSCALL);
        nops(4);
        op(OP_SYSCALL);
        nops(8);
        ret();
        run(seg);
        expect("exc", arm, seg, SYS, exc());
        expect("EPC", arm, seg, at(seg, arms[arm].second ? 6 : 5), s_trap.epc);
        expect("BD, BT, CE", arm, seg, arms[arm].want, causeTop());
    }
    cester_assert_uint_eq(0, s_bad);
)

// When the fetch itself faults there is no opcode, and CE is from the last one
// that ran, the one in the slot of the jump. BD is clear.
CESTER_MAYBE_TEST(fetch_fault_cause_ce, exception_state,
    for (unsigned mode = 0; mode < MODES; mode++) for (unsigned kind = 0; kind < 3; kind++)
    for (unsigned slot = 0; slot < 4; slot++) for (unsigned before = 1; before < 4; before++) {
        uint32_t seg = modeSeg(mode);
        uint32_t arm = (kind << 12) | (slot << 8) | (mode << 4) | before;
        if (before == slot) continue;
        begin();
        uint32_t target = kind == 0 ? 0x1f800000u : kind == 1 ? BAD_ADDR : at(seg, 20) + 2;
        s_before.ce = before;
        s_trap.in[0] = target;
        nops(4);
        op(OP_JR(A0));
        op(s_ce[slot]);
        // neither what follows the jump nor what is at the target counts
        while (s_n < 32) op(s_ce[slot ^ 1]);
        ret();
        runMode(mode);
        expect("exc", arm, seg, kind == 2 ? ADEL : IBE, exc());
        expect("EPC", arm, seg, target, s_trap.epc);
        expect("BD, BT, CE", arm, seg, slot, causeTop());
        expect("BadVaddr", arm, seg, kind == 2 ? target : BADV_BEFORE, s_trap.badv);
    }
    cester_assert_uint_eq(0, s_bad);
)

// In the delay slot of a taken branch or jump the lateness counts from the
// branch target: EPC is the target, or the opcode after it from the i-cache,
// with BD clear, and nothing in cop0 leads back to the access. When the code
// still has to be fetched, it depends on where in its cache line the target is.
// In the slot of a branch that is not taken nothing is different from an access
// without a branch.
CESTER_MAYBE_TEST(dbe_in_delay_slot, exception_state,
    static const char * const names[4] = {"beq, lw", "beq, sw", "jr, lw", "bne, lw"};
    static const char * const modes[3] = {"uncached", "warm", "cold"};
    // from the target, and from the access; the last four are cold, by word in the line
    static const uint8_t fromTarget[6] = {0, 1, 2, 1, 0, 3};
    static const uint8_t fromAccess[6] = {1, 2, 2, 1, 4, 3};
    for (unsigned mode = 0; mode < MODES; mode++) for (unsigned b = 0; b < 4; b++)
    for (unsigned pad = 0; pad < 4; pad++) for (unsigned tpad = 0; tpad < 4; tpad++) {
        uint32_t seg = modeSeg(mode);
        begin();
        unsigned access = 4 + pad;
        unsigned target = 16 + tpad;
        uint32_t arm = (b << 12) | (mode << 8) | (pad << 4) | tpad;
        // the bne is not taken
        unsigned epc = b == 3 ? access + fromAccess[mode == COLD ? 2 + pad : mode] : target + fromTarget[mode == COLD ? 2 + tpad : mode];
        // bits 27-26 of the opcode after that one
        unsigned ce = (epc + 1 - (b == 3 ? access : target - 1)) & 3;
        s_before.ce = ce == 1 ? 3 : 1;
        s_trap.in[0] = BAD_ADDR;
        s_trap.in[1] = at(seg, target);
        s_warmA0 = (uint32_t)s_data;
        nops(access - 1);
        op(b == 2 ? OP_JR(A1) : b == 3 ? OP_BNE(0, 0, target - access) : OP_BEQ(0, 0, target - access));
        op(b == 1 ? OP_SW(0, 0, A0) : OP_LW(V0, 0, A0));
        while (s_n < target) op(s_ce[(s_n - access) & 3]);
        while (s_n < target + 12) op(s_ce[(s_n - target + 1) & 3]);
        ret();
        runMode(mode);
        ramsyscall_printf("  %s, %s, words %d, %d: access=%08x target=%08x EPC=%08x CAUSE=%08x BadVaddr=%08x\n", names[b], modes[mode], pad, tpad, at(seg, access), at(seg, target), s_trap.epc, s_trap.cause, s_trap.badv);
        expect("exc", arm, seg, DBE, exc());
        expect("EPC", arm, seg, at(seg, epc), s_trap.epc);
        expect("BD, BT, CE", arm, seg, ce, causeTop());
        expect("BadVaddr", arm, seg, BADV_BEFORE, s_trap.badv);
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
        op(OP_MFC0(V1, 12));
        op(OP_JALR(RA, A1));
        nops(1);
        op(OP_MTC0(A2, 12));
        nops(4);
        retBy(T9);
        while (s_n < 32) nops(1);
        for (unsigned i = 0; i < 3; i++) {
            op(body[i]);
            spad[i] = body[i];
        }
        run(KSEG1);
        for (unsigned i = 0; i < 3; i++) expect("scratchpad word", arm, KSEG1, body[i], spad[i]);
        expect("SwC", arm, KSEG1, arm >> 2, (s_trap.regs[V1] >> 17) & 1);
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
        // MAC0 = OLD, while cop2 is still usable
        op(OP_LUI(T0, OLD >> 16));
        op(OP_ORI(T0, T0, OLD));
        op(OP_MTC2(T0, 24));
        nops(2);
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
        if (!usable) {
            expect("EPC", arm, s_segs[s], at(s_segs[s], 15 + gap), s_trap.epc);
            expect("CE", arm, s_segs[s], 2, causeCE());
        } else if (arm >> 4 == 0) {
            expect("mfc2", arm, s_segs[s], OLD, s_trap.regs[V0]);
        }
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
        begin();
        uint32_t target = at(s_segs[s], 12) + (arm & 3);
        s_trap.in[0] = target;
        op(OP_MOVE(T9, RA));
        op(OP_ADDIU(V1, 0, 0));
        op(arm & 4 ? OP_JALR(RA, A0) : OP_JR(A0));
        op(OP_ADDIU(V1, 0, 5));
        nops(8);
        retBy(T9);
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

// With a branch in the slot of a jump to an address that can't be fetched, the
// failed fetch is the delay slot of that branch: BD is set, EPC is the branch.
CESTER_MAYBE_TEST(branch_in_slot_of_bad_jump, exception_state,
    static const uint32_t targets[2] = {0x1f800000u, BAD_ADDR};
    static const uint32_t branches[3] = {OP_BEQ(0, 0, 4), OP_BNE(0, 0, 4), OP_JR(A1)};
    for (unsigned mode = 0; mode < MODES; mode++) for (unsigned arm = 0; arm < 9; arm++) {
        uint32_t seg = modeSeg(mode);
        uint32_t id = (arm << 4) | mode;
        begin();
        s_before.bd = 0;
        uint32_t target = arm / 3 == 2 ? at(seg, 20) + 2 : targets[arm / 3];
        s_trap.in[0] = target;
        s_trap.in[1] = at(seg, 28);
        nops(4);
        op(OP_JR(A0));
        op(branches[arm % 3]);
        while (s_n < 32) op(OP_ADDIU(V1, V1, 1));
        ret();
        runMode(mode);
        ramsyscall_printf("  bad jump %x mode %d: exc %x EPC %08x (branch %08x) Cause %08x BadVaddr %08x\n", target, mode, exc(), s_trap.epc, at(seg, 5), s_trap.cause, s_trap.badv);
        expect("exc", id, seg, arm / 3 == 2 ? ADEL : IBE, exc());
        expect("EPC", id, seg, at(seg, 5), s_trap.epc);
        expect("BD, BT", id, seg, arm % 3 == 1 ? 2 : 3, s_trap.cause >> 30);
        expect("BadVaddr", id, seg, arm / 3 == 2 ? target : BADV_BEFORE, s_trap.badv);
    }
    cester_assert_uint_eq(0, s_bad);
)

// Code that runs past the end of the 8 MB RAM window, here from the last mirror of
// 2 MB, faults on 800000h. When that is a delay slot, BD is set and EPC is the branch.
CESTER_MAYBE_TEST(end_of_ram, exception_state,
    static const uint32_t last[4] = {OP_NOP, OP_LW(V0, 0, A1), OP_BEQ(0, 0, 4), OP_BNE(0, 0, 4)};
    volatile uint32_t * const word = (volatile uint32_t *)0xa07ffffcu;
    uint32_t saved = *word;
    s_data[0] = NEW;
    for (unsigned s = 0; s < 2; s++) for (unsigned arm = 0; arm < 4; arm++) {
        uint32_t target = s_segs[s] | 0x7ffffcu;
        *word = last[arm];
        begin();
        s_before.bd = arm < 2;
        s_trap.in[0] = target;
        s_trap.in[1] = (uint32_t)s_data;
        nops(4);
        op(OP_JR(A0));
        op(OP_ADDIU(V0, 0, 5));
        nops(4);
        ret();
        run(s_segs[s]);
        expect("exc", arm, s_segs[s], IBE, exc());
        expect("EPC", arm, s_segs[s], arm < 2 ? target + 4 : target, s_trap.epc);
        expect("BD, BT", arm, s_segs[s], arm < 2 ? 0 : arm == 2 ? 3 : 2, s_trap.cause >> 30);
        expect("v0", arm, s_segs[s], arm == 1 ? NEW : 5, s_trap.regs[V0]);
        expect("BadVaddr", arm, s_segs[s], BADV_BEFORE, s_trap.badv);
    }
    *word = saved;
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
        op(OP_ADDIU(V0, 0, 0));
        nops(5);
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
            expect("BD", arm, s_segs[s], 0, s_trap.cause >> 31);
            expect("DCIC", arm, s_segs[s], dcic | 3, s_trap.dcic);
            expect("v0", arm, s_segs[s], hit == 10 ? 1 : 0, s_trap.regs[V0]);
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
        unsigned hit = kd == (seg != KUSEG);
        expect("exc", arm, seg, hit ? BP : NONE, exc());
        if (hit) expect("EPC", arm, seg, at(seg, 10), s_trap.epc);
        else expect("v0", arm, seg, 7, s_trap.regs[V0]);
    }
    cester_assert_uint_eq(0, s_bad);
)

// A breakpoint on the opcode in a delay slot sets BD, with EPC at the branch;
// BT is set too if the branch is taken. On the branch or on its target BD is
// clear. CE is from the opcode that ran before the one that matched.
CESTER_MAYBE_TEST(bpc_break_delay_slot, exception_state,
    const uint32_t all = DCIC_DE | DCIC_PCE | DCIC_KD | DCIC_UD | DCIC_TR;
    static const uint32_t branches[4] = {OP_BEQ(0, 0, 8), OP_BNE(0, 0, 8), OP_JR(A3), OP_JALR(RA, A3)};
    for (unsigned s = 0; s < 2; s++) for (unsigned b = 0; b < 4; b++) for (unsigned where = 0; where < 3; where++) {
        uint32_t arm = (b << 4) | where;
        unsigned taken = b != 1;
        unsigned hit = where == 0 ? 10 : where == 1 ? 11 : 19;
        // the opcode before the branch is XORI, the one in the slot ADDIU, and
        // the one that runs before word 19 the slot's or LUI
        unsigned ce = where == 0 ? 2 : where == 1 ? (branches[b] >> 26) & 3 : taken ? 1 : 3;
        begin();
        s_before.bd = where != 1;
        s_before.ce = ce == 3 ? 2 : 3;
        s_trap.in[0] = all;
        s_trap.in[1] = at(s_segs[s], hit);
        s_trap.in[2] = 0xffffffffu;
        s_trap.in[3] = at(s_segs[s], 19);
        op(OP_MOVE(T9, RA));
        op(OP_MTC0(A2, 11));
        op(OP_MTC0(A1, 3));
        op(OP_MTC0(A0, 7));
        nops(4);
        op(OP_ADDIU(V0, 0, 1));
        op(OP_XORI(0, 0, 0));
        op(branches[b]);
        op(OP_ADDIU(V0, V0, 2));
        while (s_n < 19) op(OP_LUI(0, 0));
        nops(4);
        op(OP_MTC0(0, 7));
        nops(3);
        retBy(T9);
        run(s_segs[s]);
        expect("exc", arm, s_segs[s], BP, exc());
        expect("vector", arm, s_segs[s], 0x40, s_trap.vector);
        expect("EPC", arm, s_segs[s], at(s_segs[s], where == 2 ? 19 : 10), s_trap.epc);
        expect("BD, BT, CE", arm, s_segs[s], (where != 1 ? 0 : taken ? 0xc : 8) | ce, causeTop());
        expect("DCIC", arm, s_segs[s], all | 3, s_trap.dcic);
        expect("v0", arm, s_segs[s], where == 2 ? 3 : 1, s_trap.regs[V0]);
    }
    cester_assert_uint_eq(0, s_bad);
)

// The trace break stops at any branch or jump, taken or not, before it runs.
// BD is clear, unless that branch is itself in a delay slot: the last arm turns
// the break on too late for one branch and in time for the next, in its slot.
CESTER_MAYBE_TEST(trace_break, exception_state,
    const uint32_t all = DCIC_DE | DCIC_TE | DCIC_KD | DCIC_UD | DCIC_TR;
    for (unsigned s = 0; s < 2; s++) for (unsigned arm = 0; arm < 9; arm++) {
        uint32_t dcic = arm == 5 ? all & ~DCIC_TE : arm == 6 ? all & ~DCIC_TR : all;
        begin();
        s_trap.in[0] = dcic;
        s_trap.in[1] = at(s_segs[s], 20);
        s_before.bd = arm < 7;
        s_before.ce = arm == 7 ? 1 : 2;
        op(OP_MOVE(T9, RA));
        op(arm < 7 ? OP_MTC0(A0, 7) : OP_NOP);
        nops(8);
        if (arm >= 7) op(OP_MTC0(A0, 7));
        else op(OP_NOP);
        op(OP_NOP);
        op(arm == 1 || arm == 8 ? OP_BNE(0, 0, 7) : arm == 2 ? OP_JR(A1) : arm == 3 ? OP_JALR(RA, A1) : arm == 4 ? OP_NOP : OP_BEQ(0, 0, 7));
        op(arm >= 7 ? OP_BEQ(0, 0, 6) : OP_ORI(0, 0, 0));
        op(OP_LUI(0, 0));
        nops(5);
        op(OP_XORI(0, 0, 0));
        op(OP_MFC0(V1, 7));
        op(OP_NOP);
        op(OP_MTC0(0, 7));
        nops(3);
        retBy(T9);
        run(s_segs[s]);
        unsigned hit = arm < 4 || arm >= 7;
        expect("exc", arm, s_segs[s], hit ? BP : NONE, exc());
        if (hit) {
            // CE is from the opcode that would have run next
            expect("BD, BT, CE", arm, s_segs[s], arm < 4 ? 1 : arm == 7 ? 0xe : 0xb, causeTop());
            // jalr has not linked
            expect("ra", arm, s_segs[s], s_trap.regs[T9], s_trap.regs[RA]);
            expect("vector", arm, s_segs[s], 0x40, s_trap.vector);
            expect("EPC", arm, s_segs[s], at(s_segs[s], 12), s_trap.epc);
            expect("DCIC", arm, s_segs[s], dcic | 0x21, s_trap.dcic);
        } else {
            expect("DCIC", arm, s_segs[s], arm == 6 ? dcic | 0x21 : dcic, s_trap.regs[V1]);
        }
    }
    cester_assert_uint_eq(0, s_bad);
)
