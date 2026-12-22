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
 * The GPUSTAT bits that follow GP1(08h) and GP0(E1h).11, and the dot clock of
 * GP1(08h) = 00h..03h and 40h..43h. Timer 0 counts dots and timer 2 CPU cycles
 * over 1000 hblanks of timer 1. An NTSC scanline is 3413 video clocks, and the
 * dot counter gets the whole dots that fit in it, 3413 / divider rounded down.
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
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
#define LINES 1000
#define MIRROR_BITS 0x007f4000
// Another texture page for each arm. GPUSTAT.0-3 shows that the write arrived.
#define E1_LOW(g, e) (5 + (g) * 2 + (e))

static const uint8_t s_modes[8] = {0x00, 0x01, 0x02, 0x03, 0x40, 0x41, 0x42, 0x43};
static uint32_t s_base;
static uint32_t s_mirror[8];    // GPUSTAT after GP1(08h) = 1 << n, n = 7 with bit 0 set too
static uint32_t s_e1[2][2];     // [GP1(09h).0][GP0(E1h).11]
static uint32_t s_dots[8];
static uint32_t s_milli[8];     // video clocks per dot, times 1000
static uint32_t s_cycles[8];
static unsigned s_lost;
static int s_v0;
static int s_interruptsWereEnabled;
static int s_timeoutIsSeen;

static void settle(void) {
    for (volatile int k = 0; k < 40000; k++);
}

// Two reads that agree to within a few counts: a counter on another clock can
// be caught while it changes.
static uint16_t readCounter(int n) {
    uint16_t b = COUNTERS[n].value;
    for (int i = 0; i < 100; i++) {
        uint16_t a = b;
        b = COUNTERS[n].value;
        if ((uint16_t)(b - a) < 64) return b;
    }
    s_lost++;
    return b;
}

static void dotMode(int i) {
    ramsyscall_printf("RUN gp1_08=%02x\n", s_modes[i]);
    GPU_STATUS = 0x08000000 | s_modes[i];
    settle();
    COUNTERS[0].mode = TM_CLK_EXTERNAL;
    COUNTERS[1].mode = TM_CLK_EXTERNAL;
    COUNTERS[2].mode = 0;
    uint16_t line = readCounter(1);
    for (unsigned g = 0; g < 100000 && readCounter(1) == line; g++);
    uint16_t last[3] = {readCounter(0), readCounter(1), readCounter(2)};
    int32_t sum[3] = {0, 0, 0};
    // The differences are signed, so a misread is taken back by the next read
    // and does not add a whole turn of the counter.
    for (unsigned g = 0; g < 2000000 && sum[1] < LINES; g++) {
        for (int n = 2; n >= 0; n--) {
            int c = n == 2 ? 1 : n == 1 ? 0 : 2;
            uint16_t v = readCounter(c);
            sum[c] += (int16_t)(v - last[c]);
            last[c] = v;
        }
    }
    if (sum[1] != LINES) s_lost++;
    uint32_t dots = sum[0];
    s_dots[i] = dots;
    s_milli[i] = dots ? 3413u * LINES * 1000u / dots : 0;
    s_cycles[i] = sum[2];
    ramsyscall_printf("DOT gp1_08=%02x lines=%d dots=%d cycles=%d clocks-per-dot*1000=%d\n", s_modes[i], sum[1], dots,
                      sum[2], s_milli[i]);
}

static void assertDivider(int i, uint32_t divider) {
    cester_assert_uint_gt(s_milli[i], divider * 1000 - 20);
    cester_assert_uint_lt(s_milli[i], divider * 1000 + 20);
}
)

CESTER_BEFORE_ALL(gpustatmirror,
    s_interruptsWereEnabled = enterCriticalSection();
    IMASK = 0;
    GPU_STATUS = 0x00000000;
    s_timeoutIsSeen = gpuTimeoutIsSeen();
    s_v0 = (GPU_STATUS & 0x2000) == 0;
    GPU_STATUS = 0x08000000;
    settle();
    s_base = GPU_STATUS;
    ramsyscall_printf("GPUSTAT %08x v0=%d\n", s_base, s_v0);

    for (int b = 0; b < 8; b++) {
        GPU_STATUS = 0x00000000;
        uint32_t mode = b == 7 ? 0x81 : 1u << b;
        GPU_STATUS = 0x08000000 | mode;
        settle();
        s_mirror[b] = GPU_STATUS;
        ramsyscall_printf("MIRROR gp1_08=%02x gpustat=%08x\n", mode, s_mirror[b]);
    }

    GPU_STATUS = 0x00000000;
    for (int g = 0; g < 2; g++) {
        for (int e = 0; e < 2; e++) {
            GPU_STATUS = 0x09000000 | g;
            GPU_DATA = 0xe1000000 | (e ? 0x800 : 0) | E1_LOW(g, e);
            settle();
            s_e1[g][e] = GPU_STATUS;
            ramsyscall_printf("E1BIT11 gp1_09=%d e1.11=%d gpustat=%08x\n", g, e, s_e1[g][e]);
        }
    }
    GPU_DATA = 0xe1000000;
    gpuWaitIdle();
    GPU_STATUS = 0x09000000;

    for (int i = 0; i < 8; i++) dotMode(i);
)

CESTER_AFTER_ALL(gpustatmirror,
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

// Every wait ended and no counter read was lost. This test reads no VRAM.
CESTER_TEST(noTimeouts, gpustatmirror,
    cester_assert_int_eq(1, s_timeoutIsSeen);
    cester_assert_uint_eq(0, g_gpuTimeouts);
    cester_assert_uint_eq((0), g_gpuReads);
    cester_assert_uint_eq(0, s_lost);
)

// Bits 0-1 show in GPUSTAT.17-18, 2 in 19, 3 in 20, 4 in 21, 5 in 22, 6 in 16,
// and no other of these bits is set. All are 0 after GP1(08h) = 0.
CESTER_TEST(modeBitsShowInGpustat, gpustatmirror,
    static const uint8_t bit[7] = {17, 18, 19, 20, 21, 22, 16};
    cester_assert_uint_eq(0x14000000, s_base & (0x14000000 | MIRROR_BITS));
    for (int b = 0; b < 7; b++) cester_assert_uint_eq((1u << bit[b]), (s_mirror[b] & MIRROR_BITS));
)

// Bit 7 shows in GPUSTAT.14 on the v2 GPU. The v0 GPU leaves it 0.
// Bit 0 is written with it and shows that the write arrived.
CESTER_MAYBE_TEST(reverseBitShowsOnV2Only, gpustatmirror,
    cester_assert_uint_eq((s_v0 ? 0x20000 : 0x24000), (s_mirror[7] & MIRROR_BITS));
)

// GP0(E1h).11 shows in GPUSTAT.15 on the v2 GPU once GP1(09h).0 is set, with
// 1 MB of VRAM too. The v0 GPU leaves it 0.
CESTER_MAYBE_TEST(texpageBit11NeedsTheGate, gpustatmirror,
    for (int g = 0; g < 2; g++) {
        for (int e = 0; e < 2; e++) {
            uint32_t bit15 = !s_v0 && g && e ? 0x8000 : 0;
            cester_assert_uint_eq((bit15 | E1_LOW(g, e)), (s_e1[g][e] & 0x87ff));
        }
    }
)

CESTER_TEST(dividersWithoutBit6, gpustatmirror,
    assertDivider(0, 10);
    assertDivider(1, 8);
    assertDivider(2, 5);
    assertDivider(3, 4);
)

// Bit 6 gives 7 clocks per dot whatever bits 0-1 say. Redux keeps the 512/640
// rate for 42h/43h, so this is hardware-only.
CESTER_MAYBE_TEST(bit6OverridesBits0And1, gpustatmirror,
    for (int i = 4; i < 8; i++) assertDivider(i, 7);
)

// The scanline length the dividers are worked out from, by the CPU clock: 3413
// clocks of 53.693175 MHz are 2152.9 cycles of 33.8688 MHz.
CESTER_MAYBE_TEST(scanlineIs3413VideoClocks, gpustatmirror,
    for (int i = 0; i < 8; i++) {
        cester_assert_uint_gt(s_cycles[i], 2151 * LINES);
        cester_assert_uint_lt(s_cycles[i], 2155 * LINES);
    }
)

// The whole dots of a scanline, 341, 426, 682 and 853, and 487 with bit 6.
CESTER_MAYBE_TEST(dotsPerLine, gpustatmirror,
    static const uint16_t dots[8] = {341, 426, 682, 853, 487, 487, 487, 487};
    for (int i = 0; i < 8; i++) cester_assert_uint_eq(dots[i], ((s_dots[i] + LINES / 2) / LINES));
)
