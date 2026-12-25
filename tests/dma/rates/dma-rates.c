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

// How many cycles a word takes on the bus, for the channels that read or feed
// an internal unit (DMA0, DMA1, DMA6) and for the expansion port (DMA5), and
// what the block size does on DMA1 and DMA4.
//
// A burst is timed with a load from root counter 2, a CHCR store, eight nops
// and a second load from the counter whose result is used. The CPU gets that
// value only when the bus is free again. The empty loop is the same code with
// CHCR bits 24 and 28 clear. A rate is the difference between two lengths, so
// the fixed part drops out. The smallest of several runs is used, as some
// of them take up to 15 cycles more.
//
//   DMA0, DMA1 and DMA6 move one word per cycle.
//   DMA5 follows the delays in DEV0 (1F801008h). With the BIOS value 0013243Fh
//   a word takes about 20 cycles.
//   A DMA1 block of up to 32 words waits for the MDEC. A larger one runs to its
//   end but has wrong words in it.
//   The SPU sets the pace of DMA4, so its block size hardly matters.

#include <stdint.h>

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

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

#define P ramsyscall_printf
#define T2V HW_U32(0xbf801120)
#define T2M HW_U32(0xbf801124)
#define DEV0 HW_U32(0xbf801008)
#define DEV4 HW_U32(0xbf801014)
#define MDEC_CMD HW_U32(0xbf801820)
#define MDEC_CTRL HW_U32(0xbf801824)
#define SPUCNT HW_U16(0xbf801daa)
#define SPUSTAT HW_U16(0xbf801dae)
#define SPU_ADDR HW_U16(0xbf801da6)
#define SPU_TCTRL HW_U16(0xbf801dac)
#define BUSY 0x01000000u
#define PHYS(p) ((uint32_t)(p) & 0x1fffffffu)
#define LIMIT 400000u

static uint32_t s_out[1024] __attribute__((aligned(16)));
static uint32_t s_ref[1024] __attribute__((aligned(16)));
static uint32_t s_in[128] __attribute__((aligned(16)));
static uint32_t s_stream[32] __attribute__((aligned(16)));
static uint32_t s_min, s_max, s_done, s_ready;

static void delay(unsigned n) { while (n--) __asm__ volatile(""); }
static int wait(int ch) {
    uint32_t n = 0;
    while ((DMA_CTRL[ch].CHCR & BUSY) && n < LIMIT) n++;
    if (n < LIMIT) return 1;
    dmaStop(ch);
    return 0;
}
static __attribute__((noinline, aligned(32))) uint32_t timed(uint32_t ch, uint32_t chcr) {
    uint32_t t0, t1;
    __asm__ volatile(".set push\n.set noreorder\n"
                     "lw %0, 0(%2)\n"
                     "nop\n"
                     "sw %4, 0(%3)\n"
                     ".rept 8\nnop\n.endr\n"
                     "lw %1, 0(%2)\n"
                     "nop\n"
                     "move %1, %1\n"
                     ".set pop\n"
                     : "=&r"(t0), "=&r"(t1)
                     : "r"(0xbf801120), "r"(0xbf801088u + 16 * ch), "r"(chcr)
                     : "memory");
    return (t1 - t0) & 0xffff;
}
static void startStats(void) { s_min = 0xffffffffu; s_max = 0; s_done = 0; s_ready = 0; }
static void addStat(uint32_t t) {
    if (t < s_min) s_min = t;
    if (t > s_max) s_max = t;
}

// --- DMA6 and DMA5: forced bursts ---
#define RUNS 16
static uint32_t burst(int ch, uint32_t words, uint32_t chcr) {
    startStats();
    for (int r = 0; r <= RUNS; r++) {
        s_out[0] = s_out[words - 1] = 0xdeadbeefu;
        DMA_CTRL[ch].MADR = PHYS(ch == 6 ? &s_out[words - 1] : s_out);
        DMA_CTRL[ch].BCR = 0x10000u | words;
        uint32_t t = timed(ch, chcr);
        int ok = wait(ch);
        if (!r) continue; /* fills the i-cache */
        addStat(t);
        s_done += ok && s_out[0] != 0xdeadbeefu && s_out[words - 1] != 0xdeadbeefu;
    }
    P("RATE DMA%d words=%d chcr=%08x: %d..%d done=%d\n", ch, words, chcr, s_min, s_max, s_done);
    return s_min;
}

// --- MDEC ---
static const uint32_t s_scale[32] = {
    0x5a825a82, 0x5a825a82, 0x5a825a82, 0x5a825a82, 0x6a6d7d8a, 0x18f8471c, 0xb8e3e707, 0x82759592,
    0x30fb7641, 0x89becf04, 0xcf0489be, 0x764130fb, 0xe7076a6d, 0xb8e38275, 0x7d8a471c, 0x959218f8,
    0xa57d5a82, 0x5a82a57d, 0xa57d5a82, 0x5a82a57d, 0x8275471c, 0x6a6d18f8, 0xe7079592, 0xb8e37d8a,
    0x89be30fb, 0xcf047641, 0x7641cf04, 0x30fb89be, 0xb8e318f8, 0x82756a6d, 0x95927d8a, 0xe707471c,
};
static void mdecPut(uint32_t w) {
    uint32_t n = 0;
    while ((MDEC_CTRL & 0x40000000u) && n < 100000) n++;
    MDEC_CMD = w;
}
static void mdecReset(void) {
    MDEC_CTRL = 0x80000000u;
    /* DMA enables written too soon after the reset are lost. */
    for (int i = 0; i < 2000; i++) (void)MDEC_CTRL;
    MDEC_CTRL = 0x60000000u;
}
// Flat 8x8 blocks, each with its own grey, are decoded until the MDEC asks for
// DMA1. 15bpp takes 30 blocks of five macroblocks, 8bpp 32 blocks.
static void mdecPicture(int mono) {
    volatile uint16_t *h = (volatile uint16_t *)(0xa0000000u | PHYS(s_stream));
    for (int i = 0; i < 64; i++) h[i] = 0xfe00;
    for (int b = 0; b < (mono ? 32 : 30); b++) h[2 * b] = (1 << 10) | ((!mono && b % 6 < 2 ? 0 : b * 7 - 100) & 0x3ff);
    mdecReset();
    mdecPut(0x40000001u);
    for (int i = 0; i < 32; i++) mdecPut(0x08080808u);
    mdecPut(0x60000000u);
    for (int i = 0; i < 32; i++) mdecPut(s_scale[i]);
    mdecPut(mono ? 0x28000020u : 0x38000020u);
    for (int i = 0; i < 32; i++) mdecPut(h[2 * i] | (h[2 * i + 1] << 16));
    uint32_t n = 0;
    while (!(MDEC_CTRL & 0x08000000u) && n < 100000) n++;
    s_ready += n < 100000;
    delay(3000);
}
// One block of a quantization table. chcr without bit 24 is the empty loop.
static uint32_t mdecIn(uint32_t words, uint32_t chcr) {
    startStats();
    uint32_t left = 0;
    for (int i = 0; i < 32; i++) s_in[i] = 0x08080808u;
    for (int r = 0; r <= RUNS; r++) {
        mdecReset();
        mdecPut(0x40000001u);
        delay(500);
        s_ready += (MDEC_CTRL & 0x1000ffffu) == 0x1000001fu;
        DMA_CTRL[0].MADR = PHYS(s_in);
        DMA_CTRL[0].BCR = 0x10000u | words;
        uint32_t t = timed(0, chcr);
        int ok = wait(0);
        left = MDEC_CTRL & 0xffff;
        if (!r) continue;
        addStat(t);
        s_done += ok && left == ((31 - words) & 0xffff);
    }
    P("RATE DMA0 words=%d chcr=%08x: %d..%d ready=%d done=%d\n", words, chcr, s_min, s_max, s_ready, s_done);
    return s_min;
}
static uint32_t mdecOut(uint32_t words, uint32_t chcr) {
    startStats();
    for (int r = 0; r <= RUNS; r++) {
        mdecPicture(1);
        s_out[0] = s_out[words - 1] = s_out[words] = 0xdeadbeefu;
        DMA_CTRL[1].MADR = PHYS(s_out);
        DMA_CTRL[1].BCR = 0x10000u | words;
        uint32_t t = timed(1, chcr);
        int ok = wait(1);
        if (!r) continue;
        addStat(t);
        s_done += ok && s_out[0] != 0xdeadbeefu && s_out[words - 1] != 0xdeadbeefu && s_out[words] == 0xdeadbeefu;
    }
    P("RATE DMA1 words=%d chcr=%08x: %d..%d ready=%d done=%d\n", words, chcr, s_min, s_max, s_ready, s_done);
    return s_min;
}
// Takes a picture in blocks of `size` words. Returns the words that differ from
// the same picture taken in blocks of 16.
static int s_first;
static uint32_t s_moved;
static int mdecBlocks(int mono, uint32_t size, uint32_t blocks) {
    startStats();
    for (int k = 0; k < 2; k++) {
        uint32_t *to = k ? s_out : s_ref;
        for (int i = 0; i < 1024; i++) to[i] = 0xdeadbeefu;
        mdecPicture(mono);
        DMA_CTRL[1].MADR = PHYS(to);
        DMA_CTRL[1].BCR = k ? (blocks << 16) | size : ((mono ? 32 : 40) << 16) | 16;
        DMA_CTRL[1].CHCR = 0x01000200u;
        s_done += wait(1);
        s_moved = (DMA_CTRL[1].MADR - PHYS(to)) / 4;
        MDEC_CTRL = 0x80000000u;
    }
    int bad = 0;
    s_first = -1;
    for (uint32_t i = 0; i < size * blocks; i++) {
        if (s_out[i] == s_ref[i]) continue;
        if (s_first < 0) s_first = i;
        bad++;
    }
    P("BLOCKS DMA1 %s %d x %d: done=%d moved=%d wrong=%d first=%d\n", mono ? "8bpp" : "15bpp", blocks, size, s_done, s_moved, bad, s_first);
    return bad;
}

// --- SPU ---
static void spuMode(unsigned mode) {
    SPUCNT = (SPUCNT & ~0x0030u) | (mode << 4);
    uint32_t n = 0;
    while ((SPUSTAT & 0x0030u) != (mode << 4) && n < 100000) n++;
}
static uint32_t spuRun(uint32_t *buf, uint32_t size, uint32_t chcr) {
    SPUCNT = 0xc000;
    SPU_TCTRL = 4;
    spuMode(0);
    SPU_ADDR = 0x10000 >> 3;
    spuMode((chcr & 1) ? 2 : 3);
    delay(5000);
    DMA_CTRL[4].MADR = PHYS(buf);
    DMA_CTRL[4].BCR = ((128 / size) << 16) | size;
    uint32_t t0 = T2V;
    DMA_CTRL[4].CHCR = chcr;
    s_done += wait(4);
    uint32_t t = (T2V - t0) & 0xffff;
    uint32_t n = 0;
    while ((SPUSTAT & 0x0400u) && n < 100000) n++;
    delay(5000);
    spuMode(0);
    return t;
}
// 128 words to SPU RAM in blocks of `size`, read back with slow bus timings.
static int s_good;
static uint32_t spuBlocks(uint32_t size) {
    startStats();
    s_good = 0;
    for (int r = 0; r < 4; r++) {
        for (int i = 0; i < 128; i++) { s_in[i] = 0x50000000u + (size << 20) + (r << 16) + i; s_out[i] = 0; }
        addStat(spuRun(s_in, size, 0x01000201u));
        uint32_t dev4 = DEV4;
        DEV4 = 0x220931e1u;
        spuRun(s_out, 4, 0x01000200u);
        DEV4 = dev4;
        for (int i = 0; i < 128; i++) s_good += s_out[i] == s_in[i];
    }
    P("BLOCKS DMA4 128 words in blocks of %d: %d..%d done=%d good=%d\n", size, s_min, s_max, s_done, s_good);
    return s_min;
}

static int s_crit;
static uint32_t s_dpcr;
static uint32_t s_t2mode;
static uint32_t s_dev0;
static uint16_t s_spucnt;
static uint16_t s_spuaddr;
static uint16_t s_sputctrl;

)

CESTER_BEFORE_ALL(dma_rates,
    s_crit = enterCriticalSection();
    s_dpcr = DPCR;
    s_t2mode = T2M;
    s_dev0 = DEV0;
    s_spucnt = SPUCNT;
    s_spuaddr = SPU_ADDR;
    s_sputctrl = SPU_TCTRL;
    T2M = 0;
    DPCR = 0x0fedcba9u;
)

CESTER_AFTER_ALL(dma_rates,
    MDEC_CTRL = 0x80000000u;
    DEV0 = s_dev0;
    SPU_TCTRL = s_sputctrl;
    SPU_ADDR = s_spuaddr;
    SPUCNT = s_spucnt;
    DPCR = s_dpcr;
    T2M = s_t2mode & 0x3ff;
    if (s_crit) leaveCriticalSection();
)

// DMA6 as the known case: 256 words more take 256 cycles and about 15 for the
// rest (RAM rows, refresh).
CESTER_MAYBE_TEST(dma6_one_cycle_per_word, dma_rates,
    uint32_t none = burst(6, 256, 0x00000002u);
    cester_assert_uint_eq(0, s_done);
    uint32_t a = burst(6, 256, 0x11000002u);
    cester_assert_uint_eq(RUNS, s_done);
    uint32_t b = burst(6, 512, 0x11000002u);
    cester_assert_uint_eq(RUNS, s_done);
    cester_assert_uint_lt(none, 32);
    cester_assert_uint_ge(b - a, 256);
    cester_assert_uint_le(b - a, 288);
)

// 24 words more take 24 cycles more. Now and then every run of a program is a few cycles
// slower than that.
CESTER_MAYBE_TEST(dma0_one_cycle_per_word, dma_rates,
    uint32_t none = mdecIn(32, 0x00000201u);
    cester_assert_uint_eq(0, s_done);
    uint32_t a = mdecIn(8, 0x01000201u);
    cester_assert_uint_eq(RUNS, s_done);
    uint32_t b = mdecIn(32, 0x01000201u);
    cester_assert_uint_eq(RUNS, s_done);
    cester_assert_uint_eq(RUNS + 1, s_ready);
    P("RATE DMA0 one 32-word block: %d cycles over the empty loop\n", b - none);
    cester_assert_uint_ge(b - a, 23);
    cester_assert_uint_le(b - a, 30);
)

CESTER_MAYBE_TEST(dma1_one_cycle_per_word, dma_rates,
    uint32_t none = mdecOut(32, 0x00000200u);
    cester_assert_uint_eq(0, s_done);
    uint32_t a = mdecOut(8, 0x01000200u);
    cester_assert_uint_eq(RUNS, s_done);
    uint32_t b = mdecOut(32, 0x01000200u);
    cester_assert_uint_eq(RUNS, s_done);
    cester_assert_uint_eq(RUNS + 1, s_ready);
    P("RATE DMA1 one 32-word block: %d cycles over the empty loop\n", b - none);
    cester_assert_uint_ge(b - a, 23);
    cester_assert_uint_le(b - a, 30);
)

// The same burst with the BIOS timings for an 8bit port, with bit 12 set (16bit
// port), and with the DMA timing override at 1 (three cycles per byte).
CESTER_MAYBE_TEST(dma5_rate_follows_dev0, dma_rates,
    static const uint32_t dev0[3] = { 0x0013243fu, 0x0013343fu, 0x2113243fu };
    static const uint32_t rate10[3] = { 202, 102, 122 };
    for (int k = 0; k < 3; k++) {
        DEV0 = dev0[k];
        uint32_t a = burst(5, 128, 0x11000000u);
        uint32_t donea = s_done;
        uint32_t b = burst(5, 256, 0x11000000u);
        DEV0 = s_dev0;
        uint32_t per10 = (b - a) * 10 / 128;
        P("RATE DMA5 DEV0=%08x (was %08x): %d.%d per word\n", dev0[k], s_dev0, per10 / 10, per10 % 10);
        cester_assert_uint_eq(RUNS, donea);
        cester_assert_uint_eq(RUNS, s_done);
        cester_assert_uint_ge(per10, rate10[k] - 4);
        cester_assert_uint_le(per10, rate10[k] + 4);
    }
)

// Blocks up to 32 words give the picture. Longer ones run on without waiting
// for the MDEC and take words it has not made yet.
CESTER_MAYBE_TEST(dma1_block_limit, dma_rates,
    for (int mono = 0; mono < 2; mono++) {
        uint32_t total = mono ? 512 : 640;
        int wrong = mdecBlocks(mono, 32, total / 32);
        cester_assert_int_eq(0, wrong);
        cester_assert_uint_eq(2, s_done);
        cester_assert_uint_eq(total, s_moved);
        static const uint32_t sizes[3] = { 33, 40, 64 };
        for (int k = 0; k < 3; k++) {
            wrong = mdecBlocks(mono, sizes[k], total / sizes[k]);
            cester_assert_int_ne(0, wrong);
            cester_assert_uint_eq(2, s_done);
            /* the first 32 words were made before the DMA started */
            cester_assert_int_ge(s_first, 32);
        }
    }
)

// All block sizes take about the same time, far more than the 4 cycles per word
// of the bus: the SPU asks for the next block when it has stored the last one.
CESTER_MAYBE_TEST(dma4_block_size, dma_rates,
    static const uint32_t sizes[5] = { 1, 2, 4, 8, 16 };
    for (int k = 0; k < 5; k++) {
        uint32_t t = spuBlocks(sizes[k]);
        cester_assert_uint_eq(8, s_done);
        cester_assert_int_eq(512, s_good);
        cester_assert_uint_ge(t, 7000);
        cester_assert_uint_le(t, 9800);
    }
)
