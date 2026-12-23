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
 * Single facts about the GP1 commands:
 * - GP1 commands act at once while the GPU is drawing and its FIFO is filled
 *   with GP0 words, and those words are still carried out.
 * - The CPU can write and read VRAM under every GP1(04h) setting.
 * - Bit 9 of Y1 and Y2 in GP1(07h) counts, bits 20-23 do not.
 * - Only bit 0 of GP1(09h) does anything.
 * - GPUREAD keeps the value of the last GP1(10h) when the register changes.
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
#include "common/hardware/irq.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
#define DOTS 8
static int s_interruptsWereEnabled, s_v0, s_timeoutIsSeen;

// GP1 with the FIFO filled.
static uint32_t s_busyBefore, s_busyOff, s_busyOn, s_busyMode, s_busyQuery, s_busyEnd;
static uint16_t s_dots[2 * DOTS];

static void fifoArm(void) {
    ramsyscall_printf("RUN GP1 behind a full FIFO\n");
    gpuUpload(0, 300, 2 * DOTS, 1, 0, 0);
    GPU_STATUS = 0x08000000;
    GPU_STATUS = 0x03000000;
    GPU_STATUS = 0x04000001;
    gpuWaitIdle();
    GPU_DATA = 0x80000000;
    GPU_DATA = gpuXY(0, 0);
    GPU_DATA = gpuXY(512, 0);
    GPU_DATA = gpuXY(512, 256);
    for (int i = 0; i < DOTS; i++) {
        GPU_DATA = 0x680000f8;
        GPU_DATA = gpuXY(i * 2, 300);
    }
    s_busyBefore = GPU_STATUS;
    GPU_STATUS = 0x03000001;
    s_busyOff = GPU_STATUS;
    s_busyOff = GPU_STATUS;
    GPU_STATUS = 0x03000000;
    s_busyOn = GPU_STATUS;
    s_busyOn = GPU_STATUS;
    GPU_STATUS = 0x08000003;
    s_busyMode = GPU_STATUS;
    s_busyMode = GPU_STATUS;
    GPU_STATUS = 0x10000004;
    s_busyQuery = GPU_DATA & 0x7ffff;
    s_busyEnd = GPU_STATUS;
    gpuWaitIdle();
    GPU_STATUS = 0x08000000;
    gpuRead(0, 300, 2 * DOTS, 1, s_dots);
    ramsyscall_printf("RESULT before=%08x off=%08x on=%08x mode=%08x query=%05x end=%08x dots=%04x %04x\n", s_busyBefore,
                      s_busyOff, s_busyOn, s_busyMode, s_busyQuery, s_busyEnd, s_dots[0], s_dots[2 * DOTS - 2]);
}

// CPU transfers under each GP1(04h) setting.
static uint16_t s_dirGood[4];
static uint32_t s_dirStat[4];

static void directionArm(void) {
    for (int d = 0; d < 4; d++) {
        ramsyscall_printf("RUN CPU transfer with GP1(04h)=%d\n", d);
        gpuUpload(16, 310, 8, 2, 0, 0x7fff);
        GPU_STATUS = 0x04000000 | d;
        GPU_DATA = 0xa0000000;
        GPU_DATA = gpuXY(16, 310);
        GPU_DATA = gpuXY(8, 2);
        for (int i = 0; i < 8; i++) GPU_DATA = 0x12340000 * (d + 1) + 0x0101 * i;
        gpuWaitIdle();
        GPU_DATA = 0xc0000000;
        GPU_DATA = gpuXY(16, 310);
        GPU_DATA = gpuXY(8, 2);
        gpuWaitFor(0x08000000);
        for (int i = 0; i < 8; i++) s_dirGood[d] += GPU_DATA == (uint32_t)(0x12340000 * (d + 1) + 0x0101 * i);
        gpuWaitIdle();
        s_dirStat[d] = (GPU_STATUS >> 29) & 3;
        GPU_STATUS = 0x04000001;
        ramsyscall_printf("RESULT direction=%d words=%d\n", s_dirStat[d], s_dirGood[d]);
    }
}

// Vblank interrupts in 1200 lines.
static const uint32_t s_ranges[] = {0x10 | (0x100 << 10), 0x10 | (0x300 << 10), 0x210 | (0x100 << 10),
                                    0xf00000 | 0x10 | (0x100 << 10)};
enum { R_NORMAL, R_Y2_BIT9, R_Y1_BIT9, R_UNUSED, RANGES };
static uint16_t s_irqs[RANGES];

static void waitLines(unsigned n) {
    uint16_t start = COUNTERS[1].value;
    for (unsigned polls = 0; polls < 2000000 && (uint16_t)(COUNTERS[1].value - start) < n; polls++);
}

static void rangeArm(void) {
    for (int i = 0; i < RANGES; i++) {
        GPU_STATUS = 0x07000000 | s_ranges[i];
        waitLines(600);
        IREG = ~1u;
        uint16_t start = COUNTERS[1].value;
        for (unsigned polls = 0; polls < 2000000 && (uint16_t)(COUNTERS[1].value - start) < 1200; polls++) {
            if (IREG & 1) {
                IREG = ~1u;
                s_irqs[i]++;
            }
        }
        ramsyscall_printf("RESULT GP1(07h)=%06x irqs=%d\n", s_ranges[i], s_irqs[i]);
    }
    GPU_STATUS = 0x07000000 | s_ranges[0];
}

// GP1(09h): each of bits 1 to 23 alone, all of them together, bit 0, all bits.
enum { G_NONE = 0, G_UPPER = 24, G_BIT0 = 25, G_ALL = 26, GATES };
static uint32_t gateValue(int i) {
    return i == G_NONE ? 0 : i < G_UPPER ? 1u << i : i == G_UPPER ? 0xfffffe : i == G_BIT0 ? 1 : 0xffffff;
}
static uint16_t s_low[GATES];
static uint16_t s_high[GATES];
static uint32_t s_gateStat[GATES];
static uint32_t s_gateIndex8[GATES];

static void gateArm(void) {
    for (int i = 0; i < GATES; i++) {
        uint16_t px[2];
        gpuUpload(32, 0, 2, 1, 0, 0x1111);
        GPU_STATUS = 0x09000000 | gateValue(i);
        gpuUpload(32, 512, 2, 1, 0, 0x2222);
        gpuRead(32, 512, 2, 1, px);
        s_high[i] = px[0];
        gpuRead(32, 0, 2, 1, px);
        s_low[i] = px[0];
        s_gateStat[i] = GPU_STATUS & 0x7fffffff;
        GPU_STATUS = 0x10000008;
        s_gateIndex8[i] = GPU_DATA;
        GPU_STATUS = 0x09000000;
        ramsyscall_printf("RESULT GP1(09h)=%06x low=%04x high=%04x stat=%08x index8=%08x\n", gateValue(i), s_low[i],
                          s_high[i], s_gateStat[i], s_gateIndex8[i]);
    }
}

// GPUREAD after the register behind it has changed.
static const uint32_t s_first[4] = {0x12345, 0x01234, 0x54321, 0x23456};
static const uint32_t s_second[4] = {0x0f0f0, 0x02468, 0x3a5a5, 0x11111};
static uint32_t s_latch[4][4];
static void latchArm(void) {
    for (int i = 0; i < 4; i++) {
        uint32_t op = 0xe2000000 + (i << 24);
        gpuWaitIdle();
        GPU_DATA = op | s_first[i];
        gpuWaitIdle();
        GPU_STATUS = 0x10000002 + i;
        s_latch[i][0] = GPU_DATA & 0x7ffff;
        GPU_DATA = op | s_second[i];
        gpuWaitIdle();
        waitLines(2);
        s_latch[i][1] = GPU_DATA & 0x7ffff;
        s_latch[i][2] = GPU_DATA & 0x7ffff;
        GPU_STATUS = 0x10000002 + i;
        s_latch[i][3] = GPU_DATA & 0x7ffff;
        ramsyscall_printf("RESULT index %d: %05x, register changed: %05x %05x, asked again: %05x\n", i + 2, s_latch[i][0],
                          s_latch[i][1], s_latch[i][2], s_latch[i][3]);
    }
}
)

CESTER_BEFORE_ALL(gp1details,
    s_interruptsWereEnabled = enterCriticalSection();
    IMASK = 0;
    COUNTERS[1].mode = 0x0100;
    GPU_STATUS = 0x00000000;
    waitLines(2);
    s_v0 = (GPU_STATUS & 0x2000) == 0;
    gpuBasicSetup();
    s_timeoutIsSeen = gpuTimeoutIsSeen();
    fifoArm();
    directionArm();
    rangeArm();
    gateArm();
    latchArm();
    gpuBasicSetup();
    ramsyscall_printf("END v0=%d timeouts=%d reads=%d\n", s_v0, g_gpuTimeouts, g_gpuReads);
)

CESTER_AFTER_ALL(gp1details,
    GPU_STATUS = 0x09000000;
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(noTimeouts, gp1details,
    cester_assert_int_eq(1, s_timeoutIsSeen);
    cester_assert_uint_eq(0, g_gpuTimeouts);
    cester_assert_uint_eq(1 + GATES * 2, g_gpuReads);
)

// Bit 26 is 0 from the first read to the last, so the copy was still running,
// and bit 25 with GP1(04h)=1 is 0, so the FIFO took no more. Bit 23 is the
// display bit, bits 17-18 the horizontal resolution.
CESTER_MAYBE_TEST(gp1ActsBehindAFullFifo, gp1details,
    cester_assert_uint_eq(0, (s_busyBefore & 0x06860000));
    cester_assert_uint_eq(0x00800000, (s_busyOff & 0x06860000));
    cester_assert_uint_eq(0, (s_busyOn & 0x06860000));
    cester_assert_uint_eq(0x00060000, (s_busyMode & 0x06860000));
    cester_assert_uint_eq(1023 | (511 << 10), s_busyQuery);
    cester_assert_uint_eq(0, (s_busyEnd & 0x04000000));
    for (int i = 0; i < 2 * DOTS; i++) cester_assert_uint_eq(((i & 1) ? 0 : 0x001f), s_dots[i]);
)

CESTER_TEST(cpuTransfersInEveryDirection, gp1details,
    for (int d = 0; d < 4; d++) {
        cester_assert_uint_eq(d, s_dirStat[d]);
        cester_assert_uint_eq(8, s_dirGood[d]);
    }
)

// 1200 lines hold four vblanks, or five.
CESTER_MAYBE_TEST(bit9OfTheRangeCounts, gp1details,
    cester_assert_uint_ge(s_irqs[R_NORMAL], 4);
    cester_assert_uint_ge(s_irqs[R_UNUSED], 4);
    cester_assert_uint_eq(0, s_irqs[R_Y2_BIT9]);
    cester_assert_uint_eq(0, s_irqs[R_Y1_BIT9]);
)

// With bit 0 clear line 512 is line 0. With it set, a v2 GPU with 1 MB drops
// the write and reads FFFFh.
CESTER_MAYBE_TEST(onlyBit0OfTheSizeCounts, gp1details,
    for (int i = 0; i < GATES; i++) {
        int open = !s_v0 && i >= G_BIT0;
        cester_assert_uint_eq((open ? 0x1111 : 0x2222), s_low[i]);
        cester_assert_uint_eq((open ? 0xffff : 0x2222), s_high[i]);
        cester_assert_uint_eq(s_gateStat[G_NONE], s_gateStat[i]);
        cester_assert_uint_eq(s_gateIndex8[G_NONE], s_gateIndex8[i]);
    }
)

CESTER_TEST(answerIsNotUpdated, gp1details,
    for (int i = 0; i < 4; i++) {
        cester_assert_uint_eq(s_first[i], s_latch[i][0]);
        cester_assert_uint_eq(s_first[i], s_latch[i][1]);
        cester_assert_uint_eq(s_first[i], s_latch[i][2]);
        cester_assert_uint_eq(s_second[i], s_latch[i][3]);
    }
)
