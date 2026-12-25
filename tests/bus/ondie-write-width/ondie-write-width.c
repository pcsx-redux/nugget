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

// Store width on on-die MMIO registers. A narrow store (sb/sh) puts the whole
// source register on the 32-bit internal bus shifted left by the byte offset
// (bus = src << off*8), and the decoder latches the whole word: the CPU's
// byte-enable signals are ignored. This is the same rule DPCR and I_MASK
// already show, extended here to the DMA2 channel registers, DICR, timer 2,
// I_STAT and GP0/GP1.
//
// The one exception found: the DMA2 block-count BCR (1F8010A4h) honours the
// byte enables - a narrow store changes only the addressed lane, the rest of
// the register keeps its old value. DMA MADR and CHCR latch the full word.
//
// CHCR is mirrored at +0Ch (1F8010ACh for DMA2): reads and writes there hit the
// same register, with the same full-word store behaviour.
//
// GP0/GP1 do the same: sb +0 with a whole command in the source register sends
// all of it, and sb +3 sends its low byte as the opcode.
//
// Interrupts masked. The touched registers are put back at the end.
//
// The emulator models narrow stores to the DMA, timer and interrupt registers
// as byte-lane writes, so those cases are skipped under PCSX_TESTS and asserted
// only on hardware.

#include <stdint.h>

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "common/hardware/counters.h"
#include "common/hardware/dma.h"
#include "common/hardware/hwregs.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(

extern void rw_sb(uint32_t addr, uint32_t off, uint32_t value);
extern void rw_sh(uint32_t addr, uint32_t off, uint32_t value);
extern void rw_sw(uint32_t addr, uint32_t off, uint32_t value);

typedef enum { OP_SB, OP_SH, OP_SW } op_t;

#define DMA2_MADR   0x1f8010a0u
#define DMA2_BCR    0x1f8010a4u
#define DMA2_CHCR   0x1f8010a8u
#define DMA2_MIRROR 0x1f8010acu
#define DICR_ADDR   0x1f8010f4u
#define T2_MODE_A   0x1f801124u
#define T2_TGT_A    0x1f801128u
#define ISTAT_ADDR  0xbf801070u
#define GP0_ADDR    0x1f801810u
#define GP1_ADDR    0x1f801814u

// Bits 24 and 28 stay clear at every offset used on CHCR, so nothing starts.
#define SRC 0xAAAACCDDu

static const char *opname(op_t op) { return op == OP_SB ? "sb" : op == OP_SH ? "sh" : "sw"; }

static void do_store(op_t op, uint32_t addr, uint32_t off, uint32_t v) {
    if (op == OP_SB) rw_sb(addr, off, v);
    else if (op == OP_SH) rw_sh(addr, off, v);
    else rw_sw(addr, off, v);
}

static uint32_t lanemask(op_t op, uint32_t off) {
    if (op == OP_SB) return 0xFFu << (off * 8);
    if (op == OP_SH) return 0xFFFFu << (off * 8);
    return 0xFFFFFFFFu;
}

// The bus word a narrow store drives: the whole source shifted into place.
static uint32_t busword(uint32_t off, uint32_t src) { return src << (off * 8); }

static uint32_t pred_full(uint32_t off, uint32_t src, uint32_t mask) {
    return busword(off, src) & mask;
}
static uint32_t pred_lane(uint32_t base, op_t op, uint32_t off, uint32_t src, uint32_t mask) {
    uint32_t lm = lanemask(op, off);
    return ((base & ~lm) | (busword(off, src) & lm)) & mask;
}

// Write baseline via sw, run the op, read back, return the masked readback.
static uint32_t run_arm(const char *reg, uint32_t addr, uint32_t mask, op_t op, uint32_t off, uint32_t base) {
    rw_sw(addr, 0, base);
    do_store(op, addr, off, SRC);
    uint32_t got = *(volatile uint32_t *)addr & mask;
    ramsyscall_printf("%-9s %s +%d base=%08x got=%08x full=%08x lane=%08x\n", reg, opname(op), (int)off, base, got,
                      pred_full(off, SRC, mask), pred_lane(base, op, off, SRC, mask));
    return got;
}

static int make_timer2_bit6(void) {
    IREG = ~0x40u; // acknowledge timer2 in I_STAT
    COUNTERS[2].target = 0x40;
    COUNTERS[2].value = 0;
    COUNTERS[2].mode = TM_RESET_TARGET | TM_IRQ_TARGET | TM_IRQ_REPEAT;
    int ok = 0;
    for (int g = 0; g < 4000000; g++) {
        if (IREG & 0x40u) { ok = 1; break; }
    }
    COUNTERS[2].mode = 0; // stop
    return ok;
}

static uint32_t gpustat_settled(void) {
    (void)GPU_STATUS;
    (void)GPU_STATUS;
    return GPU_STATUS;
}

static int s_irqWasOn;
static uint32_t s_imask, s_dicr, s_istat, s_gpustat;
static uint32_t s_madr, s_bcr, s_chcr;
static uint16_t s_tmode, s_ttgt;

)

CESTER_BEFORE_ALL(onwidth,
    s_irqWasOn = enterCriticalSection();
    s_imask = IMASK;
    s_dicr = DICR;
    s_istat = IREG;
    s_gpustat = GPU_STATUS;
    s_madr = DMA_CTRL[DMA_GPU].MADR;
    s_bcr = DMA_CTRL[DMA_GPU].BCR;
    s_chcr = DMA_CTRL[DMA_GPU].CHCR;
    s_tmode = COUNTERS[2].mode;
    s_ttgt = COUNTERS[2].target;
    IMASK = 0;
)

CESTER_AFTER_ALL(onwidth,
    DMA_CTRL[DMA_GPU].MADR = s_madr;
    DMA_CTRL[DMA_GPU].BCR = s_bcr;
    DMA_CTRL[DMA_GPU].CHCR = s_chcr;
    COUNTERS[2].mode = s_tmode;
    COUNTERS[2].target = s_ttgt;
    rw_sw(GP1_ADDR, 0, 0x03000000u | ((s_gpustat >> 23) & 1u)); // restore display enable
    rw_sw(GP0_ADDR, 0, 0xE1000000u | (s_gpustat & 0x7ffu)); // restore the texpage
    DICR = s_dicr;
    IREG = s_istat;
    IMASK = s_imask;
    if (s_irqWasOn) leaveCriticalSection();
)

// DMA2 MADR (24-bit) latches the whole shifted word: byte enables ignored.
CESTER_MAYBE_TEST(madr_full_word, onwidth,
    const uint32_t m = 0x00FFFFFFu, b = 0x00112233u;
    cester_assert_uint_eq(pred_full(0, SRC, m), run_arm("MADR", DMA2_MADR, m, OP_SB, 0, b));
    cester_assert_uint_eq(pred_full(1, SRC, m), run_arm("MADR", DMA2_MADR, m, OP_SB, 1, b));
    cester_assert_uint_eq(pred_full(2, SRC, m), run_arm("MADR", DMA2_MADR, m, OP_SB, 2, b));
    cester_assert_uint_eq(pred_full(3, SRC, m), run_arm("MADR", DMA2_MADR, m, OP_SB, 3, b));
    cester_assert_uint_eq(pred_full(0, SRC, m), run_arm("MADR", DMA2_MADR, m, OP_SH, 0, b));
    cester_assert_uint_eq(pred_full(2, SRC, m), run_arm("MADR", DMA2_MADR, m, OP_SH, 2, b));
)

// DMA2 BCR honours the byte enables: only the addressed lane changes. This is
// the exception to the on-die rule.
CESTER_TEST(bcr_byte_lanes, onwidth,
    const uint32_t m = 0xFFFFFFFFu, b = 0x11223344u;
    for (int o = 0; o < 4; o++) {
        uint32_t got = run_arm("BCR", DMA2_BCR, m, OP_SB, o, b);
        cester_assert_uint_eq(pred_lane(b, OP_SB, o, SRC, m), got);
        cester_assert_uint_ne(pred_full(o, SRC, m), got); // not the full word
    }
    cester_assert_uint_eq(pred_lane(b, OP_SH, 0, SRC, m), run_arm("BCR", DMA2_BCR, m, OP_SH, 0, b));
    cester_assert_uint_eq(pred_lane(b, OP_SH, 2, SRC, m), run_arm("BCR", DMA2_BCR, m, OP_SH, 2, b));
)

// DMA2 CHCR latches the whole shifted word in its defined bits. Offsets that
// would drive bits 24/28 (start, trigger) are skipped so no transfer starts.
CESTER_MAYBE_TEST(chcr_full_word, onwidth,
    const uint32_t m = 0x00770703u, b = 0x00770703u;
    cester_assert_uint_eq(pred_full(0, SRC, m), run_arm("CHCR", DMA2_CHCR, m, OP_SB, 0, b));
    cester_assert_uint_eq(pred_full(1, SRC, m), run_arm("CHCR", DMA2_CHCR, m, OP_SB, 1, b));
    cester_assert_uint_eq(pred_full(2, SRC, m), run_arm("CHCR", DMA2_CHCR, m, OP_SB, 2, b));
    cester_assert_uint_eq(pred_full(0, SRC, m), run_arm("CHCR", DMA2_CHCR, m, OP_SH, 0, b));
    cester_assert_uint_eq(pred_full(2, SRC, m), run_arm("CHCR", DMA2_CHCR, m, OP_SH, 2, b));
)

// CHCR is mirrored at +0Ch: reads and writes there hit the same register, and
// a narrow store through the mirror full-word latches the same way.
CESTER_MAYBE_TEST(chcr_mirror, onwidth,
    const uint32_t m = 0x00770703u;
    rw_sw(DMA2_CHCR, 0, 0x00550203u);
    cester_assert_uint_eq(0x00550203u & m, *(volatile uint32_t *)DMA2_MIRROR & m);
    rw_sw(DMA2_MIRROR, 0, 0x00220701u);
    cester_assert_uint_eq(0x00220701u & m, *(volatile uint32_t *)DMA2_CHCR & m);
    cester_assert_uint_eq(pred_full(0, SRC, m), run_arm("CHCRmir", DMA2_MIRROR, m, OP_SB, 0, 0x00770703u));
    cester_assert_uint_eq(pred_full(2, SRC, m), run_arm("CHCRmir", DMA2_MIRROR, m, OP_SB, 2, 0x00770703u));
)

// DICR channel-enable/master bits (16-23) latch the whole shifted word. sb +2 is
// a control: a byte-lane register would read the same there.
CESTER_MAYBE_TEST(dicr_full_word, onwidth,
    const uint32_t m = 0x00FF0000u, b = 0x00FF0000u;
    cester_assert_uint_eq(pred_full(0, SRC, m), run_arm("DICR", DICR_ADDR, m, OP_SB, 0, b));
    cester_assert_uint_eq(pred_full(1, SRC, m), run_arm("DICR", DICR_ADDR, m, OP_SB, 1, b));
    cester_assert_uint_eq(pred_full(2, SRC, m), run_arm("DICR", DICR_ADDR, m, OP_SB, 2, b));
    cester_assert_uint_eq(pred_full(3, SRC, m), run_arm("DICR", DICR_ADDR, m, OP_SB, 3, b));
    cester_assert_uint_eq(pred_full(0, SRC, m), run_arm("DICR", DICR_ADDR, m, OP_SH, 0, b));
)

// Timer2 TARGET (low 16 bits) latches the whole shifted word. sh +0 is a control.
CESTER_MAYBE_TEST(timer_target_full_word, onwidth,
    const uint32_t m = 0x0000FFFFu, b = 0x00003344u;
    COUNTERS[2].mode = 0;
    cester_assert_uint_eq(pred_full(0, SRC, m), run_arm("T2_TGT", T2_TGT_A, m, OP_SB, 0, b));
    cester_assert_uint_eq(pred_full(1, SRC, m), run_arm("T2_TGT", T2_TGT_A, m, OP_SB, 1, b));
    cester_assert_uint_eq(pred_full(2, SRC, m), run_arm("T2_TGT", T2_TGT_A, m, OP_SB, 2, b));
    cester_assert_uint_eq(pred_full(0, SRC, m), run_arm("T2_TGT", T2_TGT_A, m, OP_SH, 0, b));
    cester_assert_uint_eq(pred_full(2, SRC, m), run_arm("T2_TGT", T2_TGT_A, m, OP_SH, 2, b));
)

// Timer2 MODE control bits (0-9) latch the whole shifted word. sh +0 is a control.
CESTER_MAYBE_TEST(timer_mode_full_word, onwidth,
    const uint32_t m = 0x000003FFu, b = 0x00000355u;
    cester_assert_uint_eq(pred_full(0, SRC, m), run_arm("T2_MODE", T2_MODE_A, m, OP_SB, 0, b));
    cester_assert_uint_eq(pred_full(1, SRC, m), run_arm("T2_MODE", T2_MODE_A, m, OP_SB, 1, b));
    cester_assert_uint_eq(pred_full(0, SRC, m), run_arm("T2_MODE", T2_MODE_A, m, OP_SH, 0, b));
    cester_assert_uint_eq(pred_full(2, SRC, m), run_arm("T2_MODE", T2_MODE_A, m, OP_SH, 2, b));
)

// I_STAT acknowledges by writing 0 to a bit. A byte store respects no byte
// enable: an sb at +1 drives 0x0000xx00, whose byte 0 is zero, so it
// acknowledges all of bits 0-7 - including timer2's bit 6 that we armed.
CESTER_MAYBE_TEST(istat_byte_acks_low_byte, onwidth,
    // positive control: the timer really sets bit 6, and a 0 in byte 0 clears it
    cester_assert_true(make_timer2_bit6());
    uint32_t before = IREG;
    rw_sb(ISTAT_ADDR, 0, 0x00u);
    uint32_t after = IREG;
    ramsyscall_printf("I_STAT    sb+0=00 before=%08x after=%08x (posctl)\n", before, after);
    cester_assert_true((before >> 6) & 1);
    cester_assert_true(!((after >> 6) & 1));

    // control: an sb at +0 of 0xFF keeps bits 0-7, bit 6 stays set
    cester_assert_true(make_timer2_bit6());
    before = IREG;
    rw_sb(ISTAT_ADDR, 0, 0xFFu);
    after = IREG;
    ramsyscall_printf("I_STAT    sb+0=FF before=%08x after=%08x (keep)\n", before, after);
    cester_assert_true((after >> 6) & 1);

    // effect: an sb at +1 (byte 0 of the bus = 0) acks the whole low byte
    cester_assert_true(make_timer2_bit6());
    before = IREG;
    rw_sb(ISTAT_ADDR, 1, 0xFFu);
    after = IREG;
    ramsyscall_printf("I_STAT    sb+1=FF before=%08x after=%08x (full-word ack)\n", before, after);
    cester_assert_true((before >> 6) & 1);
    cester_assert_true(!((after >> 6) & 1));
)

// GP0/GP1 decode no address lane. A byte store to +3 lands the command opcode
// in bits 24-31 and the GPU runs it, so A0/A1 are ignored and the shifted word
// reaches the port; sb +0 with the opcode in the unselected bytes shows that all
// four arrive. GP1(03)=0 turns the display on; GP0(E1) clears texpage.
CESTER_TEST(gpu_ports_ignore_address_lane, onwidth,
    rw_sw(GP1_ADDR, 0, 0x03000001u); // display off
    uint32_t pre = gpustat_settled();
    rw_sb(GP1_ADDR, 3, 0x03u); // bus 0x03000000 -> GP1(03) param 0 -> display on
    uint32_t post = gpustat_settled();
    ramsyscall_printf("GP1       sb+3(03) pre=%08x(dis=%d) post=%08x(dis=%d)\n", pre, (pre >> 23) & 1, post,
                      (post >> 23) & 1);
    cester_assert_true((pre >> 23) & 1);   // display was disabled
    cester_assert_true(!((post >> 23) & 1)); // byte store enabled it

    // sb +0: bits 8-31 of the source register arrive as well
    rw_sw(GP1_ADDR, 0, 0x03000001u);
    pre = gpustat_settled();
    rw_sb(GP1_ADDR, 0, 0x03000000u);
    post = gpustat_settled();
    ramsyscall_printf("GP1       sb+0(03000000) pre=%08x post=%08x\n", pre, post);
    cester_assert_true((pre >> 23) & 1);
    cester_assert_true(!((post >> 23) & 1));

    rw_sw(GP0_ADDR, 0, 0xE100003Fu); // texpage, low GPUSTAT bits set
    uint32_t g0pre = gpustat_settled();
    rw_sb(GP0_ADDR, 3, 0xE1u); // bus 0xE1000000 -> GP0(E1) params 0 -> low bits cleared
    uint32_t g0post = gpustat_settled();
    ramsyscall_printf("GP0       sb+3(E1) pre=%08x(low=%03x) post=%08x(low=%03x)\n", g0pre, g0pre & 0x7FF, g0post,
                      g0post & 0x7FF);
    cester_assert_uint_eq(0x3Fu, g0pre & 0x7FF);
    cester_assert_uint_eq(0x00u, g0post & 0x7FF);

    rw_sb(GP0_ADDR, 0, 0xE1000025u);
    g0post = gpustat_settled();
    ramsyscall_printf("GP0       sb+0(E1000025) post=%08x(low=%03x)\n", g0post, g0post & 0x7FF);
    cester_assert_uint_eq(0x25u, g0post & 0x7FF);
)
