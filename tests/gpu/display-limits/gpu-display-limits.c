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
/*
 * How far the display ranges and the vertical counter go, in hblanks of timer
 * 1 between vblank IRQs.
 * - GP1(07h) Y2 raises IRQ0 up to the last scanline of the frame: 106h in NTSC
 *   and 139h in PAL without interlace, 105h and 137h with it. One more line
 *   and there is no IRQ0 at all.
 * - Hblank is the time outside the GP1(06h) range. With X1=X2, or X2 past the
 *   end of the scanline, hblank never starts. With X1 past the end of the
 *   scanline it never ends. Timer 1 counts no hblanks in either case. Vblank
 *   goes on as usual.
 * - The vertical counter is 10 bits wide. Turning interlace on near the end of
 *   a long frame makes it miss the end of the frame and count to 1023.
 */

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include <stdint.h>

#include "../common/gpu-readback.h"
#include "common/hardware/counters.h"
#include "common/hardware/dma.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
static int s_interruptsWereEnabled;
static int s_v0;

#define NONE 0xffff
#define DISP_V(y1, y2) (0x07000000 | (y1) | ((y2) << 10))
static const uint8_t s_mode[4] = {0x00, 0x24, 0x08, 0x2c};
static const char *const s_modeName[4] = {"ntsc-p", "ntsc-i", "pal-p", "pal-i"};
static uint16_t s_irq[4][5][5];
static uint16_t s_hb[12][3];
static int s_palRuns;
static uint16_t s_over[2][8][3];

static void setMode(uint32_t mode, uint32_t v) {
    GPU_STATUS = 0x00000000;
    GPU_STATUS = 0x06c60260;
    GPU_STATUS = v;
    GPU_STATUS = 0x05000000;
    GPU_STATUS = 0x08000000 | mode;
    GPU_STATUS = 0x03000000;
}

// Hblanks until the next vblank IRQ, NONE if there is none in `budget`.
static uint16_t waitIrq(unsigned budget) {
    IREG = ~1u;
    uint16_t start = COUNTERS[1].value;
    for (unsigned g = 0; g < 600000; g++) {
        if (IREG & 1) {
            IREG = ~1u;
            return COUNTERS[1].value - start;
        }
        if ((uint16_t)(COUNTERS[1].value - start) > budget) return NONE;
    }
    return NONE;
}

static void waitCycles(uint32_t n) {
    uint16_t last = COUNTERS[2].value;
    uint32_t sum = 0;
    while (sum < n / 8) {
        uint16_t now = COUNTERS[2].value;
        sum += (uint16_t)(now - last);
        last = now;
    }
}

static void sweep(int m, int k, int y2) {
    ramsyscall_printf("RUN y2 %s %03xh\n", s_modeName[m], y2);
    setMode(s_mode[m], DISP_V(0x10, y2));
    for (int i = 0; i < 5; i++) s_irq[m][k][i] = waitIrq(1200);
    ramsyscall_printf("Y2 %s %03xh first %d then %d %d %d %d\n", s_modeName[m], y2, s_irq[m][k][0], s_irq[m][k][1],
                      s_irq[m][k][2], s_irq[m][k][3], s_irq[m][k][4]);
}

// Hblank edges and vblank IRQs in 1000000 CPU cycles, and the cycles of a
// 60000 cycle window that timer 0 counts when it pauses during hblank.
// from: 0 = the normal range just before, 1 = a range that never leaves hblank.
static void hblankArm(int k, uint32_t x1, uint32_t x2, int from) {
    ramsyscall_printf("RUN hblank x1=%03xh x2=%03xh\n", x1, x2);
    setMode(0, DISP_V(0x10, 0x100));
    if (from) {
        GPU_STATUS = 0x06f00e00;
        waitCycles(20000);
    }
    GPU_STATUS = 0x06000000 | x1 | (x2 << 12);
    waitCycles(1000000);
    IREG = ~1u;
    uint16_t start = COUNTERS[1].value;
    int irqs = 0;
    for (int i = 0; i < 100; i++) {
        waitCycles(10000);
        if (IREG & 1) {
            irqs++;
            IREG = ~1u;
        }
    }
    s_hb[k][0] = COUNTERS[1].value - start;
    s_hb[k][1] = irqs;
    COUNTERS[0].mode = TM_SYNC_EN;
    waitCycles(60000);
    s_hb[k][2] = COUNTERS[0].value;
    COUNTERS[0].mode = 0;
    ramsyscall_printf("HBLANK x1=%03xh x2=%03xh from=%d lines=%d irqs=%d outside=%d\n", x1, x2, from, s_hb[k][0], irqs, s_hb[k][2]);
}

// Interlace on near the end of a long frame: the counter misses the end.
static void overrun(int pal, int k, uint32_t quarter, int y2) {
    uint32_t cyc = pal ? 2148 : 2152;
    ramsyscall_printf("RUN overrun pal=%d at line %d/4 y2=%d\n", pal, quarter, y2);
    setMode(pal ? 8 : 0, DISP_V(0x10, 0x100));
    waitIrq(1200);
    waitIrq(1200);
    waitCycles(cyc * (quarter - 0x400) / 4);
    GPU_STATUS = 0x08000024 | (pal ? 8 : 0);
    // Vblank is on since line 100h. It has to end at Y1 before Y2 can start it.
    GPU_STATUS = DISP_V(y2 == 0x100 ? 0x10 : y2 - 20, y2);
    s_over[pal][k][0] = waitIrq(1300);
    GPU_STATUS = DISP_V(0x10, 0x100);
    s_over[pal][k][1] = waitIrq(1300);
    s_over[pal][k][2] = waitIrq(1300);
    ramsyscall_printf("OVER pal=%d at=%d/4 y2=%d irq %d then %d %d\n", pal, quarter, y2, s_over[pal][k][0],
                      s_over[pal][k][1], s_over[pal][k][2]);
}

// IRQ0 comes every frame while Y2 is a scanline of it, and never above.
static void assertSweep(int m, int last, int first, int second) {
    for (int k = 0; k < 5; k++) {
        int y2 = (m >= 2 ? 0x136 : 0x104) + k;
        for (int i = 1; i < 5; i++) {
            int got = s_irq[m][k][i];
            if (y2 > last) {
                cester_assert_int_eq(NONE, s_irq[m][k][0]);
                cester_assert_int_eq(NONE, got);
            } else {
                int beside = s_irq[m][k][i == 1 ? 2 : i - 1];
                cester_assert_int_eq(first + second, beside + got);
                cester_assert_int_eq(1, (got == first || got == second));
            }
        }
    }
}

// Timer 0 counts CPU cycles outside hblank here, 60000 at most.
static void assertHblank(int k, int lines, int low, int high) {
    if (lines) {
        cester_assert_int_ge(s_hb[k][0], lines - 3);
        cester_assert_int_le(s_hb[k][0], lines + 3);
    } else {
        cester_assert_int_eq(0, s_hb[k][0]);
    }
    cester_assert_int_eq(2, s_hb[k][1]);
    cester_assert_int_ge(s_hb[k][2], low);
    cester_assert_int_le(s_hb[k][2], high);
}

static void assertNear(int want, int got) {
    cester_assert_int_ge(got, want - 1);
    cester_assert_int_le(got, want + 1);
}
)

CESTER_BEFORE_ALL(displaylimits,
    s_interruptsWereEnabled = enterCriticalSection();
    IMASK = 0;
    GPU_STATUS = 0x00000000;
    for (volatile int k = 0; k < 40000; k++);
    s_v0 = (GPU_STATUS & 0x2000) == 0;
    ramsyscall_printf("GPUSTAT %08x v0=%d\n", GPU_STATUS, s_v0);

    COUNTERS[1].mode = TM_CLK_EXTERNAL;
    COUNTERS[2].mode = TM_CLK_DIV8;
    setMode(8, DISP_V(0x10, 0x100));
    waitIrq(1200);
    s_palRuns = waitIrq(1200) != NONE;
    ramsyscall_printf("PAL mode runs: %d\n", s_palRuns);
    for (int m = 0; m < 4; m++) {
        for (int k = 0; k < 5 && (m < 2 || s_palRuns); k++) sweep(m, k, (m >= 2 ? 0x136 : 0x104) + k);
    }
    static const uint16_t ranges[12][3] = {
        {0x260, 0xc60, 0}, {0x260, 0x260, 0}, {0x260, 0x260, 1}, {0x000, 0x000, 0}, {0x000, 0x000, 1}, {0x260, 0xfff, 0},
        {0x260, 0xfff, 1}, {0xe00, 0xf00, 0}, {0xe00, 0xe00, 0}, {0xe00, 0xe00, 1}, {0xc60, 0x260, 0}, {0x260, 0xc60, 1},
    };
    for (int k = 0; k < 12; k++) hblankArm(k, ranges[k][0], ranges[k][1], ranges[k][2]);
    for (int p = 0; p < 1 + s_palRuns; p++) {
        uint32_t q = p ? 1249 : 1047;
        overrun(p, 0, q - 8, 0x100);
        overrun(p, 1, q, 0x100);
        overrun(p, 2, q, 400);
        overrun(p, 3, q, 600);
        overrun(p, 4, q, 1000);
        overrun(p, 5, q, 1022);
        overrun(p, 6, q, 1023);
        overrun(p, 7, q + 8, 0x100);
    }
)

CESTER_AFTER_ALL(displaylimits,
    GPU_STATUS = 0x00000000;
    GPU_STATUS = 0x09000000;
    GPU_STATUS = 0x08000000;
    GPU_STATUS = 0x03000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

// The limits below need this case: IRQ0 does come at a Y2 inside the frame.
CESTER_TEST(irqEveryFrameAtLine104h, displaylimits,
    for (int i = 1; i < 5; i++) cester_assert_int_eq(263, s_irq[0][0][i]);
)

CESTER_MAYBE_TEST(ntscLastLineIs106h, displaylimits,
    assertSweep(0, 0x106, 263, 263);
)

CESTER_MAYBE_TEST(ntscInterlacedLastLineIs105h, displaylimits,
    assertSweep(1, 0x105, 263, 262);
)

// One SCPH-1001 has no video timing at all in PAL mode.
CESTER_MAYBE_TEST(palLastLineIs139h, displaylimits,
    if (s_palRuns) assertSweep(2, 0x139, 314, 314);
)

CESTER_MAYBE_TEST(palInterlacedLastLineIs137h, displaylimits,
    if (s_palRuns) assertSweep(3, 0x137, 313, 312);
)

CESTER_MAYBE_TEST(normalRangesHaveHblanks, displaylimits,
    assertHblank(0, 465, 44000, 46000);
    assertHblank(11, 465, 44000, 46000);
    // X1 above X2: outside hblank from X1 to the end of the line and from its start to X2.
    assertHblank(10, 465, 14000, 16000);
)

CESTER_MAYBE_TEST(noHblankWithZeroWidthOrX2PastTheLine, displaylimits,
    for (int k = 1; k < 7; k++) assertHblank(k, 0, 59900, 60300);
)

CESTER_MAYBE_TEST(endlessHblankWithX1PastTheLine, displaylimits,
    for (int k = 7; k < 10; k++) assertHblank(k, 0, 0, 0);
)

// Two lines before and after the window the frame ends as usual.
CESTER_MAYBE_TEST(interlaceOnOutsideTheWindow, displaylimits,
    for (int p = 0; p < 1 + s_palRuns; p++) {
        assertNear(p ? 259 : 260, s_over[p][0][0]);
        assertNear(256, s_over[p][7][0]);
    }
)

// The counter goes on from line 261 (312 in PAL), so IRQ0 comes at every Y2 up
// to 1023, and line 0 follows line 1023.
CESTER_MAYBE_TEST(counterRunsTo1023, displaylimits,
    static const uint16_t y2[7] = {0, 0, 400, 600, 1000, 1022, 1023};
    for (int p = 0; p < 1 + s_palRuns; p++) {
        int line = p ? 312 : 261;
        assertNear(1024 - line + 256, s_over[p][1][0]);
        for (int k = 2; k < 7; k++) {
            assertNear(y2[k] - line, s_over[p][k][0]);
            assertNear(1024 - y2[k] + 256, s_over[p][k][1]);
        }
    }
)
