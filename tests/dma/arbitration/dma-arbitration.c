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

// Which DMA channel goes first.
//
// Two or three channels are started with their enable bits in DPCR clear, so
// they wait, and one DPCR write enables them together. They write the same
// words of RAM, each its own pattern, so the pattern left there belongs to the
// channel that went last. DMA0 only reads RAM: there the MDEC output shows
// whether it read the words before or after the other channel wrote them.
//
//   The lower priority number goes first. With the same number, the channel
//   that has waited longest since its last turn goes first.
//   1F8010F8h shows how the controller keeps track of that. Bits 0-23 hold a
//   3bit rank for each channel (DMA0 in bits 0-2) and the CPU (bits 21-23). A
//   channel that has moved a unit gets rank 0, and the ranks that were below its
//   old one go up by one. The highest rank goes first. After boot the rank of a
//   channel is its number.
//   Bits 24-30 are the results of a knockout between them.
//   DPCR bit 31 can be written and read back, and does nothing.
//   A burst that has begun goes on to its end, chopped or not. A channel with a
//   lower priority number has to wait for it as well.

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
#define GP0 HW_U32(0xbf801810)
#define GP1 HW_U32(0xbf801814)
#define T2V HW_U32(0xbf801120)
#define T2M HW_U32(0xbf801124)
#define DEV4 HW_U32(0xbf801014)
#define MDEC_CMD HW_U32(0xbf801820)
#define MDEC_CTRL HW_U32(0xbf801824)
#define SPUCNT HW_U16(0xbf801daa)
#define SPUSTAT HW_U16(0xbf801dae)
#define SPU_ADDR HW_U16(0xbf801da6)
#define SPU_TCTRL HW_U16(0xbf801dac)
#define CD_ADDRESS HW_U8(0xbf801800)
#define CD_HCHPCTL HW_U8(0xbf801803)
#define BUSY 0x01000000u
#define PHYS(p) ((uint32_t)(p) & 0x1fffffffu)
#define LO24(p) ((uint32_t)(p) & 0xffffffu)
#define LIMIT 400000u
#define ENABLE(ch) (8u << (4 * (ch)))
#define PRIO(ch, p) ((uint32_t)(p) << (4 * (ch)))
#define ARBITER HW_U32(0xbf8010f8)

#define REGION 24
#define POISON 0xdeadbeefu
static uint32_t s_region[REGION] __attribute__((aligned(16)));
static uint32_t s_big[0x8000] __attribute__((aligned(16)));
static uint32_t s_src[1024] __attribute__((aligned(16)));
static uint32_t s_loop[8] __attribute__((aligned(16)));
static uint32_t s_stream[32] __attribute__((aligned(16)));
static const uint32_t *s_to[7];
static int s_words[7];
static int s_ready;
static uint32_t s_port; /* what DMA5 reads */

static void delay(unsigned n) { while (n--) __asm__ volatile(""); }
static int wait(int ch) {
    uint32_t n = 0;
    while ((DMA_CTRL[ch].CHCR & BUSY) && n < LIMIT) n++;
    return n < LIMIT;
}
static void gpuReset(void) {
    GP1 = 0x01000000;
    GP1 = 0x04000000;
    delay(500);
}
static void spuMode(unsigned mode) {
    SPUCNT = (SPUCNT & ~0x0030u) | (mode << 4);
    uint32_t n = 0;
    while ((SPUSTAT & 0x0030u) != (mode << 4) && n < 100000) n++;
}
static void stopAll(void) {
    for (int ch = 0; ch < 7; ch++)
        if (DMA_CTRL[ch].CHCR & BUSY) dmaStop(ch);
    delay(3000);
    gpuReset();
    spuMode(0);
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
// Tables, and the command for 32 words of 8bpp picture.
static void mdecStart(void) {
    MDEC_CTRL = 0x80000000u;
    /* DMA enables written too soon after the reset are lost. */
    for (int i = 0; i < 2000; i++) (void)MDEC_CTRL;
    MDEC_CTRL = 0x60000000u;
    mdecPut(0x40000001u);
    for (int i = 0; i < 32; i++) mdecPut(0x08080808u);
    mdecPut(0x60000000u);
    for (int i = 0; i < 32; i++) mdecPut(s_scale[i]);
    mdecPut(0x28000020u);
}
#define MDEC_GREY 0xe4e4e4e4u /* what the blocks below decode to */
static void mdecStream(void) {
    for (int i = 0; i < 32; i++) s_stream[i] = i < 8 ? 0xfe000464u : 0xfe00fe00u;
}

// --- one channel over the region ---
#define SPU_WORD(i) (0x44440000u + (i))
#define GPU_WORD(i) (0x22220000u + (i))
// SPU RAM and VRAM hold a ramp each for DMA4 and DMA2 to read back.
static void loadDevices(void) {
    for (int i = 0; i < 64; i++) s_src[i] = SPU_WORD(i);
    SPUCNT = 0xc000;
    SPU_TCTRL = 4;
    spuMode(0);
    SPU_ADDR = 0x10000 >> 3;
    spuMode(2);
    DPCR = ENABLE(4);
    DMA_CTRL[4].MADR = PHYS(s_src);
    DMA_CTRL[4].BCR = 0x00100004u;
    DMA_CTRL[4].CHCR = 0x01000201u;
    wait(4);
    delay(5000);
    spuMode(0);
    DEV4 = 0x220931e1u; /* reads of SPU RAM need slower strobes */
    gpuReset();
    GP0 = 0xa0000000u;
    GP0 = 0;
    GP0 = 0x00010020u;
    for (int i = 0; i < 16; i++) GP0 = GPU_WORD(i);
    mdecStream();
    CD_ADDRESS = 0;
    CD_HCHPCTL = 0x80;
    delay(500);
}
// Starts a channel towards `to`. Its device already asks for it, or CHCR bit 28
// stands in for that. The enable bit in DPCR is still clear.
static void start(int ch, uint32_t *to, int words) {
    uint32_t n = 0;
    s_to[ch] = to;
    s_words[ch] = words;
    DMA_CTRL[ch].MADR = PHYS(ch == 6 ? to + words - 1 : to);
    DMA_CTRL[ch].BCR = 0x10000u | words;
    switch (ch) {
        case 6:
            DMA_CTRL[6].CHCR = 0x11000002u;
            break;
        case 5:
        case 3:
            DMA_CTRL[ch].CHCR = 0x11000000u;
            break;
        case 4:
            spuMode(0);
            SPU_ADDR = 0x10000 >> 3;
            spuMode(3);
            while (!(SPUSTAT & 0x0080u) && n < 100000) n++;
            delay(2000);
            DMA_CTRL[4].CHCR = 0x01000200u;
            break;
        case 2:
            gpuReset();
            GP0 = 0xc0000000u;
            GP0 = 0;
            GP0 = 0x00010020u;
            while (!(GP1 & 0x08000000u) && n < 100000) n++;
            GP1 = 0x04000003u;
            delay(100);
            DMA_CTRL[2].CHCR = 0x01000200u;
            break;
        case 1:
            mdecStart();
            for (int i = 0; i < 32; i++) mdecPut(s_stream[i]);
            while (!(MDEC_CTRL & 0x08000000u) && n < 100000) n++;
            delay(3000);
            DMA_CTRL[1].CHCR = 0x01000200u;
            break;
    }
    s_ready += n < 100000;
}
// Is word i of the region what this channel writes there? DMA5 reads the same
// expansion address over and over. Without a disc command DMA3 writes changing
// leftovers of the sector buffer: -1, unknown.
static int isFrom(int ch, int i) {
    int k = &s_region[i] - s_to[ch];
    uint32_t v = s_region[i];
    if (k < 0 || k >= s_words[ch]) return 0;
    switch (ch) {
        case 6: return v == (k ? LO24(&s_region[i - 1]) : 0xffffffu);
        case 5: return v == s_port;
        case 4: return v == SPU_WORD(k);
        case 2: return v == GPU_WORD(k);
        case 1: return v == MDEC_GREY;
    }
    return -1;
}
static int countFrom(int ch, int from, int to) {
    int n = 0;
    for (int i = from; i < to; i++) n += isFrom(ch, i) == 1;
    return n;
}
static void poison(void) { for (int i = 0; i < REGION; i++) s_region[i] = POISON; }
static int countPoison(int from, int to) {
    int n = 0;
    for (int i = from; i < to; i++) n += s_region[i] == POISON;
    return n;
}
// Two nodes without words that point at each other: DMA2 asks for the bus all
// the time and never ends by itself.
static void startLoop(void) {
    s_loop[0] = LO24(&s_loop[4]);
    s_loop[4] = LO24(&s_loop[0]);
    gpuReset();
    GP1 = 0x04000002u;
    DMA_CTRL[2].MADR = PHYS(s_loop);
    DMA_CTRL[2].BCR = 0;
    DMA_CTRL[2].CHCR = 0x01000401u;
}

// --- ranks ---
static uint32_t s_scratch[32] __attribute__((aligned(16)));
static int s_rank[8];
static void readRanks(void) {
    uint32_t v = ARBITER;
    for (int i = 0; i < 8; i++) s_rank[i] = (v >> (3 * i)) & 7;
}
static uint32_t packRanks(void) {
    uint32_t v = 0;
    for (int i = 0; i < 8; i++) v |= s_rank[i] << (3 * i);
    return v;
}
static void served(int ch) {
    int old = s_rank[ch];
    for (int i = 0; i < 8; i++)
        if (s_rank[i] < old) s_rank[i]++;
    s_rank[ch] = 0;
}
// One transfer on one channel, with nothing else going on.
static int solo(int ch) {
    DPCR = 0x03333333u;
    if (ch == 0) {
        MDEC_CTRL = 0x80000000u;
        for (int i = 0; i < 2000; i++) (void)MDEC_CTRL;
        MDEC_CTRL = 0x60000000u;
        mdecPut(0x40000001u);
        for (int i = 0; i < 32; i++) s_scratch[i] = 0x08080808u;
        delay(500);
        DMA_CTRL[0].MADR = PHYS(s_scratch);
        DMA_CTRL[0].BCR = 0x00010020u;
        DMA_CTRL[0].CHCR = 0x01000201u;
    } else {
        start(ch, s_scratch, 16);
    }
    DPCR = 0x03333333u | ENABLE(ch);
    int ok = wait(ch);
    stopAll();
    return ok;
}

// Channels a < b over the same 16 words. Returns how many runs had a first; the
// others had b first. s_odd counts runs that show neither.
static int s_odd, s_early;
static int race(int a, int b, int pa, int pb, int inLoop, int runs) {
    int firstA = 0;
    int firstB = 0;
    s_odd = s_early = s_ready = 0;
    for (int r = 0; r < runs; r++) {
        uint32_t prio = 0x07777777u & ~PRIO(a, 7) & ~PRIO(b, 7) & ~PRIO(2, inLoop ? 7 : 0);
        prio |= PRIO(a, pa) | PRIO(b, pb) | (inLoop ? PRIO(2, 3) : 0);
        uint32_t on = ENABLE(a) | ENABLE(b);
        poison();
        DPCR = prio;
        if (r & 1) {
            start(b, s_region, 16);
            start(a, s_region, 16);
        } else {
            start(a, s_region, 16);
            start(b, s_region, 16);
        }
        if (inLoop) {
            startLoop();
            on |= ENABLE(2);
            DPCR = prio | ENABLE(2);
            delay(300);
        }
        if (countPoison(0, 16) != 16 || !(DMA_CTRL[a].CHCR & BUSY) || !(DMA_CTRL[b].CHCR & BUSY)) s_early++;
        DPCR = prio | on;
        int ok = wait(a);
        ok &= wait(b);
        if (inLoop) ok &= (DMA_CTRL[2].CHCR & BUSY) != 0;
        int na = countFrom(a, 0, 16);
        int nb = countFrom(b, 0, 16);
        int isA = a == 3 ? nb == 0 : na == 16;
        int isB = b == 3 ? na == 0 : nb == 16;
        if (!ok || countPoison(0, 16) || isA == isB) s_odd++;
        else if (isB) firstA++;
        else firstB++;
        stopAll();
    }
    P("RACE DMA%d prio %d, DMA%d prio %d%s: DMA%d first %d, DMA%d first %d, odd %d, early %d, ready %d\n", a, pa, b, pb,
      inLoop ? ", beside a list" : "", a, firstA, b, firstB, s_odd, s_early, s_ready);
    return firstA;
}
)

CESTER_BODY(
// DMA0 (32 words of picture) against channel b, which writes the first 16 of
// them. The first grey is only right when DMA0 has read the words first.
static uint32_t s_grey[32] __attribute__((aligned(16)));
static int raceMdec(int b, int p0, int pb, int inLoop, int runs) {
    int first0 = 0;
    s_odd = s_early = s_ready = 0;
    for (int r = 0; r < runs; r++) {
        for (int i = 0; i < 32; i++) s_grey[i] = s_stream[i];
        uint32_t prio = 0x07777770u & ~PRIO(b, 7) & ~PRIO(2, inLoop ? 7 : 0);
        prio |= PRIO(0, p0) | PRIO(b, pb) | (inLoop ? PRIO(2, 3) : 0);
        uint32_t on = ENABLE(0) | ENABLE(b);
        DPCR = prio;
        start(b, s_grey, 16);
        mdecStart();
        DMA_CTRL[0].MADR = PHYS(s_grey);
        DMA_CTRL[0].BCR = 0x00010020u;
        DMA_CTRL[0].CHCR = 0x01000201u;
        delay(500);
        if (inLoop) {
            startLoop();
            on |= ENABLE(2);
            DPCR = prio | ENABLE(2);
            delay(300);
        }
        if (s_grey[0] != s_stream[0] || !(DMA_CTRL[0].CHCR & DMA_CTRL[b].CHCR & BUSY)) s_early++;
        DPCR = prio | on;
        int ok = wait(0);
        ok &= wait(b);
        if (inLoop) ok &= (DMA_CTRL[2].CHCR & BUSY) != 0;
        uint32_t n = 0;
        while ((MDEC_CTRL & 0x80000000u) && n < 20000) n++;
        uint32_t out = n < 20000 ? MDEC_CMD : 0;
        if (!ok || s_grey[0] == s_stream[0]) s_odd++;
        else if (out == MDEC_GREY) first0++;
        MDEC_CTRL = 0x80000000u;
        stopAll();
    }
    P("RACE DMA0 prio %d, DMA%d prio %d%s: DMA0 first %d of %d, odd %d, early %d\n", p0, b, pb,
      inLoop ? ", beside a list" : "", first0, runs, s_odd, s_early);
    return first0;
}

// DMA3, DMA5 and DMA6 together, after one transfer each in the order given. The
// channel `wide` has all 24 words, the next one words 0 to 15 and the last one
// words 8 to 23. Returns the runs that look as if they went in that order.
static int whose(int i) {
    if (s_region[i] == POISON) return -1;
    if (isFrom(6, i) == 1) return 6;
    if (isFrom(5, i) == 1) return 5;
    return 3;
}
static int triple(const int order[3], int wide, int inLoop, int runs) {
    static const int next[7] = { 0, 0, 0, 5, 0, 6, 3 };
    int right = 0;
    int from[7];
    int size[7];
    s_early = 0;
    for (int ch = 3; ch < 7; ch++) { from[ch] = 0; size[ch] = 16; }
    size[wide] = REGION;
    from[next[next[wide]]] = 8;
    for (int r = 0; r < runs; r++) {
        for (int k = 0; k < 3; k++) solo(order[k]);
        uint32_t prio = 0x03333333u;
        uint32_t on = ENABLE(3) | ENABLE(5) | ENABLE(6);
        poison();
        DPCR = prio;
        start(3, s_region + from[3], size[3]);
        start(5, s_region + from[5], size[5]);
        start(6, s_region + from[6], size[6]);
        if (inLoop) {
            startLoop();
            on |= ENABLE(2);
            DPCR = prio | ENABLE(2);
            delay(300);
        }
        if (countPoison(0, REGION) != REGION) s_early++;
        DPCR = prio | on;
        int ok = wait(3);
        ok &= wait(5);
        ok &= wait(6);
        for (int i = 0; i < REGION; i++) {
            int last = -1;
            for (int k = 0; k < 3; k++) {
                int ch = order[k];
                if (i >= from[ch] && i < from[ch] + size[ch]) last = ch;
            }
            /* a word of the sector buffer can look like one of the others */
            if (whose(i) != last) ok = 0;
        }
        right += ok;
        stopAll();
    }
    P("THREE after DMA%d, DMA%d, DMA%d%s: same order %d of %d, early %d\n", order[0], order[1], order[2],
      inLoop ? ", beside a list" : "", right, runs, s_early);
    return right;
}

// DMA2 runs a list of empty nodes. DMA3 and DMA5 move 128 slices of one word,
// with CHCR bits 28 and 29 set so that they ask for every slice. All three
// want the bus the whole time. The CPU looks at the three addresses.
#define SLICES 128
#define NODES 0x4000
static int s_node, s_gap23, s_gap35, s_polls;
static int s_max3; /* words of DMA3 done when the watching ends */
static int s_late; /* DMA2 is enabled a while after the others */
static int turns(int p2, uint32_t chcr3, uint32_t chcr5) {
    for (int i = 0; i < NODES; i++) s_big[i] = i == NODES - 1 ? 0xffffffu : LO24(&s_big[i + 1]);
    uint32_t prio = 0x07373077u | PRIO(2, p2);
    uint32_t burst3 = (chcr3 & 0x600u) ? (SLICES << 16) | 1 : 0x10000u | SLICES;
    DPCR = prio;
    gpuReset();
    GP1 = 0x04000002u;
    DMA_CTRL[2].MADR = PHYS(s_big);
    DMA_CTRL[2].BCR = 0;
    DMA_CTRL[2].CHCR = 0x01000401u;
    DMA_CTRL[3].MADR = PHYS(s_src);
    DMA_CTRL[3].BCR = burst3;
    DMA_CTRL[3].CHCR = chcr3;
    DMA_CTRL[5].MADR = PHYS(s_src + 256);
    DMA_CTRL[5].BCR = (SLICES << 16) | 1;
    if (chcr5) DMA_CTRL[5].CHCR = chcr5;
    s_gap23 = s_gap35 = s_polls = s_node = s_max3 = 0;
    uint32_t on = ENABLE(2) | ENABLE(3) | (chcr5 ? ENABLE(5) : 0);
    if (s_late) {
        DPCR = prio | (on & ~ENABLE(2));
        delay(400);
    }
    DPCR = prio | on;
    int busy = 1;
    while (busy && s_polls < 200) {
        int n = (DMA_CTRL[2].MADR - PHYS(s_big)) / 4;
        int c = (DMA_CTRL[3].MADR - PHYS(s_src)) / 4;
        int e = (DMA_CTRL[5].MADR - PHYS(s_src + 256)) / 4;
        busy = ((DMA_CTRL[3].CHCR | DMA_CTRL[5].CHCR) & BUSY) != 0;
        if (!busy) break;
        int g = n > c ? n - c : c - n;
        if (g > s_gap23) s_gap23 = g;
        g = c > e ? c - e : e - c;
        if (g > s_gap35) s_gap35 = g;
        s_node = n;
        s_max3 = c;
        s_polls++;
    }
    P("TURNS DMA2 prio %d%s, DMA3 %08x, DMA5 %08x: %d polls, node %d, word %d, most apart: 2 and 3 %d, 3 and 5 %d\n", p2,
      s_late ? " enabled later" : "", chcr3, chcr5, s_polls, s_node, s_max3, s_gap23, s_gap35);
    stopAll();
    return !busy;
}

static __attribute__((noinline, aligned(32))) uint32_t timed(uint32_t chcr) {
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
                     : "r"(0xbf801120), "r"(0xbf8010e8), "r"(chcr)
                     : "memory");
    return (t1 - t0) & 0xffff;
}
static __attribute__((noinline, aligned(32))) uint32_t ramLoop(void) {
    uint32_t t0 = T2V;
    for (int i = 0; i < 256; i++) (void)*(volatile uint32_t *)(0xa0000000u | PHYS(s_src));
    return (T2V - t0) & 0xffff;
}
static uint32_t least(int dma, uint32_t chcr) {
    uint32_t low = 0xffffffffu;
    for (int i = 0; i < 9; i++) {
        DMA_CTRL[6].MADR = PHYS(&s_big[4095]);
        DMA_CTRL[6].BCR = 4096;
        uint32_t t = dma ? timed(chcr) : ramLoop();
        wait(6);
        if (t < low) low = t;
    }
    return low;
}

// DMA4 uploads 60 blocks. The SPU asks for one about every 1100 cycles, so a
// burst of 20000 cycles or more covers many requests. Root counter 2 runs at an
// eighth of the system clock here.
static uint32_t s_burstMadr, s_burstBcr, s_burstTime;
static int s_burstBlocks, s_burstOk;
static void burstBesideSpu(int ch, uint32_t chcr, uint32_t words, int p4, int pb) {
    for (int i = 0; i < 0x8000; i++) s_big[i] = 0;
    gpuReset();
    uint32_t madr = PHYS(ch == 6 ? &s_big[words - 1] : s_big);
    spuMode(0);
    SPU_ADDR = 0x10000 >> 3;
    spuMode(2);
    delay(5000);
    DPCR = (0x07777777u & ~PRIO(4, 7) & ~PRIO(ch, 7)) | PRIO(4, p4) | PRIO(ch, pb) | ENABLE(4) | ENABLE(ch);
    DMA_CTRL[4].MADR = PHYS(s_src);
    DMA_CTRL[4].BCR = (60u << 16) | 16;
    DMA_CTRL[ch].MADR = madr;
    DMA_CTRL[ch].BCR = words;
    T2M = 0x200;
    DMA_CTRL[4].CHCR = 0x01000201u;
    delay(100);
    uint32_t before = DMA_CTRL[4].BCR >> 16;
    uint32_t t0 = T2V;
    if (chcr) {
        DMA_CTRL[ch].CHCR = chcr;
        delay(10);
        s_burstOk = wait(ch);
    } else {
        /* no burst: as much time */
        uint32_t n = 0;
        while (((T2V - t0) & 0xffff) < 20000 / 8 && n < LIMIT) n++;
        s_burstOk = n < LIMIT;
    }
    s_burstTime = ((T2V - t0) & 0xffff) * 8;
    s_burstBlocks = before - (DMA_CTRL[4].BCR >> 16);
    s_burstMadr = DMA_CTRL[ch].MADR - madr;
    s_burstBcr = DMA_CTRL[ch].BCR;
    T2M = 0;
    P("BURST DMA%d %08x, %d words, prio %d, DMA4 prio %d: %d cycles, %d blocks of DMA4, MADR+%d BCR=%08x\n", ch, chcr,
      words, pb, p4, s_burstTime, s_burstBlocks, s_burstMadr, s_burstBcr);
    stopAll();
}

static int s_crit;
static uint32_t s_dpcr;
static uint32_t s_t2mode;
static uint32_t s_dev0;
static uint32_t s_dev4;
static uint16_t s_spucnt;
static uint16_t s_spuaddr;
static uint16_t s_sputctrl;

)

CESTER_BEFORE_ALL(dma_arbitration,
    s_crit = enterCriticalSection();
    s_dpcr = DPCR;
    s_t2mode = T2M;
    s_dev0 = HW_U32(0xbf801008);
    s_dev4 = DEV4;
    s_spucnt = SPUCNT;
    s_spuaddr = SPU_ADDR;
    s_sputctrl = SPU_TCTRL;
    T2M = 0;
    loadDevices();
    /* 16bit port, so that a word of DMA5 is not 0 like an empty sector buffer */
    HW_U32(0xbf801008) = s_dev0 | 0x1000u;
    if (solo(5)) s_port = s_scratch[0];
)

CESTER_AFTER_ALL(dma_arbitration,
    MDEC_CTRL = 0x80000000u;
    CD_ADDRESS = 0;
    CD_HCHPCTL = 0;
    HW_U32(0xbf801008) = s_dev0;
    DEV4 = s_dev4;
    SPU_TCTRL = s_sputctrl;
    SPU_ADDR = s_spuaddr;
    SPUCNT = s_spucnt;
    DPCR = s_dpcr;
    T2M = s_t2mode & 0x3ff;
    if (s_crit) leaveCriticalSection();
)

// Every channel alone: it waits for its enable bit, then writes its pattern.
CESTER_MAYBE_TEST(each_channel_alone, dma_arbitration,
    for (int ch = 1; ch < 7; ch++) {
        poison();
        DPCR = 0x07654321u;
        s_ready = 0;
        start(ch, s_region, 16);
        delay(20000);
        int held = countPoison(0, REGION);
        DPCR = 0x07654321u | ENABLE(ch);
        int ok = wait(ch);
        P("ALONE DMA%d ready %d held %d done %d: %08x %08x .. %08x, own words %d\n", ch, s_ready, held, ok, s_region[0],
          s_region[1], s_region[15], countFrom(ch, 0, 16));
        cester_assert_int_eq(1, s_ready);
        cester_assert_int_eq(REGION, held);
        cester_assert_int_eq(1, ok);
        cester_assert_int_eq(REGION - 16, countPoison(0, REGION));
        if (ch != 3) cester_assert_int_eq(16, countFrom(ch, 0, 16));
        stopAll();
    }
)

// All pairs of the channels that write RAM.
CESTER_MAYBE_TEST(lower_number_goes_first, dma_arbitration,
    for (int a = 1; a < 6; a++) {
        for (int b = a + 1; b < 7; b++) {
            int first = race(a, b, 1, 5, 0, 6);
            cester_assert_int_eq(6, first);
            cester_assert_int_eq(0, s_odd + s_early);
            first = race(a, b, 5, 1, 0, 6);
            cester_assert_int_eq(0, first);
            cester_assert_int_eq(0, s_odd + s_early);
        }
    }
)

// One transfer after the other, in an order that has every channel follow every
// other one. The ranks move as described at the top.
CESTER_MAYBE_TEST(ranks_follow_the_transfers, dma_arbitration,
    readRanks();
    P("RANK at the start %08x\n", ARBITER);
    int seen = 0;
    for (int i = 0; i < 8; i++) seen |= 1 << s_rank[i];
    cester_assert_int_eq(0xff, seen); /* each rank once */
    for (int gap = 1; gap < 7; gap++) {
        for (int k = 0; k < 7; k++) {
            int ch = (k * gap) % 7;
            int ok = solo(ch);
            served(ch);
            uint32_t v = ARBITER;
            cester_assert_int_eq(1, ok);
            cester_assert_uint_eq(packRanks(), v & 0xffffffu);
            readRanks();
        }
        P("RANK after DMA%d %08x\n", (6 * gap) % 7, ARBITER);
    }
)

// Bits 24-30 while nothing asks for the bus. Each compares two, by the number in
// DPCR and then by rank, and is set when the second one is ahead: DMA0 and DMA1
// in bit 30, DMA2 and DMA3 in bit 28, DMA4 and DMA5 in bit 26, DMA6 and the CPU
// in bit 24, then the winners in bits 29 and 25, and theirs in bit 27.
CESTER_BODY(
static int ahead(uint32_t dpcr, int a, int b) {
    int pa = (dpcr >> (4 * a)) & 7;
    int pb = (dpcr >> (4 * b)) & 7;
    if (pa != pb) return pa < pb ? a : b;
    return s_rank[a] > s_rank[b] ? a : b;
}
static uint32_t knockout(uint32_t dpcr) {
    int w01 = ahead(dpcr, 0, 1);
    int w23 = ahead(dpcr, 2, 3);
    int w45 = ahead(dpcr, 4, 5);
    int w67 = ahead(dpcr, 6, 7);
    int left = ahead(dpcr, w01, w23);
    int right = ahead(dpcr, w45, w67);
    int top = ahead(dpcr, left, right);
    return (w01 == 1) << 30 | (left == w23) << 29 | (w23 == 3) << 28 | (top == right) << 27 | (w45 == 5) << 26 |
           (right == w67) << 25 | (w67 == 7) << 24;
}
)
CESTER_MAYBE_TEST(knockout_bits, dma_arbitration,
    static const uint32_t some[6] = { 0x07654321u, 0x00000000u, 0x77777777u, 0x12345670u, 0x70000000u, 0x33333333u };
    uint32_t dpcr = 0x2468ace1u;
    uint32_t ones = 0;
    uint32_t zeros = 0;
    int wrong = 0;
    for (int k = 0; k < 400; k++) {
        if (!(k % 50)) solo((k / 50) * 3 % 7); /* other ranks */
        dpcr = (dpcr >> 1) ^ (-(dpcr & 1) & 0xa3000000u);
        uint32_t value = (k < 6 ? some[k] : (k & 1) ? dpcr : dpcr & 0x11111111u) & 0x77777777u;
        DPCR = value;
        readRanks();
        uint32_t v = ARBITER;
        uint32_t want = knockout(value);
        ones |= v;
        zeros |= ~v;
        if (k < 6) P("KNOCKOUT DPCR=%08x: %08x\n", value, v);
        if ((v & 0xff000000u) == want) continue;
        if (wrong++ < 5) P("KNOCKOUT DPCR=%08x: %08x, expected %08x\n", value, v, want);
    }
    cester_assert_int_eq(0, wrong);
    cester_assert_uint_eq(0x7f000000u, ones & 0xff000000u);  /* every bit was seen set */
    cester_assert_uint_eq(0xff000000u, zeros & 0xff000000u); /* and clear */
)

// With the same number, the channel whose last turn is longer ago goes first,
// also while a list with that number is running on DMA2.
CESTER_MAYBE_TEST(same_number_longest_wait_first, dma_arbitration,
    for (int inLoop = 0; inLoop < 2; inLoop++) {
        for (int a = 1; a < 6; a++) {
            for (int b = a + 1; b < 7; b++) {
                if (inLoop && (a == 2 || b == 2)) continue;
                solo(b);
                solo(a);
                int first = race(a, b, 3, 3, inLoop, 1);
                cester_assert_int_eq(0, first);
                cester_assert_int_eq(0, s_odd + s_early);
                solo(a);
                solo(b);
                first = race(a, b, 3, 3, inLoop, 1);
                cester_assert_int_eq(1, first);
                cester_assert_int_eq(0, s_odd + s_early);
                /* a was first, so it has waited longer again */
                first = race(a, b, 3, 3, inLoop, 4);
                cester_assert_int_eq(4, first);
                cester_assert_int_eq(0, s_odd + s_early);
            }
        }
    }
)

CESTER_MAYBE_TEST(dma0_against_the_others, dma_arbitration,
    for (int b = 3; b < 7; b++) {
        int first = raceMdec(b, 1, 5, 0, 3);
        cester_assert_int_eq(3, first);
        cester_assert_int_eq(0, s_odd + s_early);
        first = raceMdec(b, 5, 1, 0, 3);
        cester_assert_int_eq(0, first);
        cester_assert_int_eq(0, s_odd + s_early);
        for (int inLoop = 0; inLoop < 2; inLoop++) {
            solo(b);
            solo(0);
            first = raceMdec(b, 3, 3, inLoop, 1);
            cester_assert_int_eq(0, first);
            cester_assert_int_eq(0, s_odd + s_early);
            solo(0);
            solo(b);
            first = raceMdec(b, 3, 3, inLoop, 1);
            cester_assert_int_eq(1, first);
            cester_assert_int_eq(0, s_odd + s_early);
        }
    }
)

CESTER_MAYBE_TEST(three_at_once, dma_arbitration,
    static const int orders[6][3] = { { 3, 5, 6 }, { 3, 6, 5 }, { 5, 3, 6 }, { 5, 6, 3 }, { 6, 3, 5 }, { 6, 5, 3 } };
    for (int k = 0; k < 6; k++) {
        int right = triple(orders[k], 6, 0, 3);
        right += triple(orders[k], 3, 0, 3);
        cester_assert_int_eq(6, right);
        cester_assert_int_eq(0, s_early);
        right = triple(orders[k], 6, 1, 3);
        right += triple(orders[k], 3, 1, 3);
        cester_assert_int_eq(6, right);
    }
)

// With the same priority, three channels that always ask get one unit each in
// turn: a slice of DMA3, a slice of DMA5, a node of DMA2. With another
// priority, the list gets nothing or everything.
CESTER_MAYBE_TEST(same_number_takes_turns, dma_arbitration,
    int done = turns(3, 0x31000200u, 0x31000200u);
    cester_assert_int_eq(1, done);
    cester_assert_int_gt(s_polls, 15);
    cester_assert_int_gt(s_max3, 100);
    cester_assert_int_le(s_gap23, 2);
    cester_assert_int_le(s_gap35, 1);
    done = turns(5, 0x31000200u, 0x31000200u);
    cester_assert_int_eq(1, done);
    cester_assert_int_gt(s_max3, 100);
    /* without the list, both can move on between the CPU's two reads */
    cester_assert_int_le(s_gap35, 2);
    cester_assert_int_eq(0, s_node);
    done = turns(1, 0x31000200u, 0x31000200u);
    cester_assert_int_eq(0, done);
    cester_assert_int_gt(s_node, 500);
    cester_assert_int_eq(0, s_max3);
)

// A chopped burst does not take turns. The list stands still until the burst is
// over, also in the 16-cycle gaps the CPU gets. That is so with the same number,
// and with a better one for the list when the burst has begun before it. A list
// that is there first and has the better number does not let the burst begin.
CESTER_MAYBE_TEST(chopped_burst_keeps_the_bus, dma_arbitration,
    int done = turns(3, 0x31000200u, 0);
    cester_assert_int_eq(1, done);
    cester_assert_int_gt(s_node, 100);
    done = turns(3, 0x11400100u, 0);
    cester_assert_int_eq(1, done);
    cester_assert_int_gt(s_polls, 15);
    cester_assert_int_gt(s_max3, 100);
    cester_assert_int_le(s_node, 2);
    s_late = 1;
    done = turns(1, 0x11400100u, 0);
    s_late = 0;
    cester_assert_int_eq(1, done);
    cester_assert_int_gt(s_polls, 10);
    cester_assert_int_gt(s_max3, 100);
    cester_assert_int_le(s_node, 2);
    done = turns(1, 0x11400100u, 0);
    cester_assert_int_eq(0, done);
    cester_assert_int_gt(s_node, 500);
    cester_assert_int_eq(0, s_max3);
)

// DMA4 has the better number and does not get in between the words of a burst on
// DMA2, DMA3, DMA5 or DMA6: it moves at most one block, when the burst is over.
// MADR and BCR keep their values. Without the burst, DMA4 moves a block for each
// request of the SPU.
CESTER_MAYBE_TEST(burst_is_not_interrupted, dma_arbitration,
    burstBesideSpu(6, 0, 1, 1, 5);
    cester_assert_int_eq(1, s_burstOk);
    cester_assert_int_ge(s_burstBlocks, 15);
    static const struct { int ch; uint32_t chcr, words, time; } arms[4] = {
        { 6, 0x11000002u, 0x8000, 32768 },
        { 2, 0x11000001u, 0x8000, 32768 },
        { 3, 0x11000000u, 1024, 20000 },
        { 5, 0x11000000u, 1024, 9000 },
    };
    for (int k = 0; k < 4; k++) {
        burstBesideSpu(arms[k].ch, arms[k].chcr, arms[k].words, 1, 5);
        cester_assert_int_eq(1, s_burstOk);
        cester_assert_uint_ge(s_burstTime, arms[k].time);
        cester_assert_int_le(s_burstBlocks, 1);
        cester_assert_uint_eq(0, s_burstMadr);
        cester_assert_uint_eq(arms[k].words, s_burstBcr);
    }
)

CESTER_MAYBE_TEST(dpcr_bit31_does_nothing, dma_arbitration,
    static const uint32_t top[4] = { 0x00000000u, 0x80000000u, 0x70000000u, 0xf0000000u };
    uint32_t loop[4];
    uint32_t burst[4];
    for (int k = 0; k < 4; k++) {
        DPCR = top[k] | 0x07654321u;
        uint32_t back = DPCR;
        DPCR = top[k] | 0x07654321u | ENABLE(6);
        s_big[0] = POISON;
        loop[k] = least(0, 0);
        uint32_t none = least(1, 0x00000002u);
        cester_assert_uint_eq(POISON, s_big[0]);
        burst[k] = least(1, 0x11000002u);
        cester_assert_uint_eq(0x00ffffffu, s_big[0]);
        P("BIT31 DPCR=%08x: 256 RAM loads %d, wait for nothing %d, for 4096 words of DMA6 %d\n", back, loop[k], none, burst[k]);
        cester_assert_uint_eq(top[k] | 0x07654321u, back);
        cester_assert_uint_lt(none, 64);
        cester_assert_uint_ge(burst[k], 4096);
        cester_assert_uint_le(loop[k] > loop[0] ? loop[k] - loop[0] : loop[0] - loop[k], 24);
        cester_assert_uint_le(burst[k] > burst[0] ? burst[k] - burst[0] : burst[0] - burst[k], 24);
    }
)
