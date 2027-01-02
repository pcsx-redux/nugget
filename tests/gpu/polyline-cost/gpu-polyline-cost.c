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
 * What a poly-line segment costs. A segment is set up while the one before it
 * is drawn, so it costs the longer of the two: its setup, or its pixels plus
 * about 13 cycles. The setup takes about 80 cycles for a gouraud segment and
 * less than 20 for a flat one. Same on the v0 and the v2 GPU. Opaque horizontal
 * segments, in CPU cycles, from the first word to GPUSTAT bits 26 and 28.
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

#include "common/syscalls/syscalls.h"
#include "tests/gpu/common/gpu-readback.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
#define SAMPLES 33
#define TOTAL 192
#define RED 0x001f

static const uint8_t s_lens[] = {16, 32, 48, 64, 96, 128};
#define NLENS 6
enum { L16, L32, L48, L64, L96, L128 };
static int s_perSegment[2][NLENS];  // by gouraud, by length
static int s_split[2][4];           // TOTAL pixels in 1, 2, 4, 8 segments
static int s_drawn[2][4];           // pixels of those that were drawn
static uint32_t s_cmd[24];
static uint16_t s_px[256];
static int s_interruptsWereEnabled;
static int s_timeoutIsSeen;

// Zigzag, or one straight line. Every vertex is the same red.
static int build(int gouraud, int segments, int length, int zigzag) {
    int n = 0;
    int x = 8;
    s_cmd[n++] = 0x480000ff | (gouraud << 28);
    for (int i = 0; i <= segments; i++) {
        if (gouraud && i) s_cmd[n++] = 0x0000ff;
        s_cmd[n++] = gpuXY(x, 8);
        x += zigzag && (i & 1) ? -length : length;
    }
    s_cmd[n++] = 0x55555555;
    return n;
}

static int once(int n) {
    gpuWaitIdle();
    COUNTERS[2].value = 0;
    for (int i = 0; i < n; i++) {
        if (i > 11) gpuWaitFor(0x02000000);
        GPU_DATA = s_cmd[i];
    }
    gpuWaitIdle();
    return COUNTERS[2].value;
}

static int median(int n) {
    int s[SAMPLES];
    for (int i = 0; i < SAMPLES; i++) {
        for (volatile int d = 0; d < i; d++);
        int v = once(n);
        int j = i;
        for (; j > 0 && s[j - 1] > v; j--) s[j] = s[j - 1];
        s[j] = v;
    }
    return s[SAMPLES / 2];
}
)

CESTER_BEFORE_ALL(polylinecost,
    s_interruptsWereEnabled = enterCriticalSection();
    gpuBasicSetup();
    s_timeoutIsSeen = gpuTimeoutIsSeen();
    COUNTERS[2].mode = 0;
    for (int g = 0; g < 2; g++) {
        for (int l = 0; l < NLENS; l++) {
            int four = median(build(g, 4, s_lens[l], 1));
            int eight = median(build(g, 8, s_lens[l], 1));
            s_perSegment[g][l] = (eight - four) / 4;
            ramsyscall_printf("RESULT gouraud %d length %d: 4 segments %d, 8 segments %d, one %d\n", g, s_lens[l], four, eight,
                              s_perSegment[g][l]);
        }
        for (int i = 0; i < 4; i++) {
            int n = build(g, 1 << i, TOTAL >> i, 0);
            s_split[g][i] = median(n);
            gpuUpload(0, 8, 256, 1, 0, 0);
            once(n);
            gpuRead(0, 8, 256, 1, s_px);
            for (int x = 0; x < 256; x++) s_drawn[g][i] += s_px[x] == RED && x >= 8 && x <= 8 + TOTAL;
        }
        ramsyscall_printf("RESULT gouraud %d %d pixels in 1, 2, 4, 8 segments: %d %d %d %d, drawn %d %d %d %d\n", g, TOTAL,
                          s_split[g][0], s_split[g][1], s_split[g][2], s_split[g][3], s_drawn[g][0], s_drawn[g][1],
                          s_drawn[g][2], s_drawn[g][3]);
    }
)

CESTER_AFTER_ALL(polylinecost,
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(noTimeouts, polylinecost,
    cester_assert_int_eq(1, s_timeoutIsSeen);
    cester_assert_uint_eq(0, g_gpuTimeouts);
    cester_assert_uint_eq(8, g_gpuReads);
)

// All the timed lines are complete, and splitting them changes no pixel.
CESTER_TEST(sameLineInAnyNumberOfSegments, polylinecost,
    for (int i = 0; i < 8; i++) cester_assert_int_eq(TOTAL + 1, s_drawn[i >> 2][i & 3]);
)

// Redux draws in no time.
CESTER_MAYBE_TEST(flatSegmentCostsItsPixels, polylinecost,
    for (int l = 0; l < NLENS; l++) {
        cester_assert_int_ge(s_perSegment[0][l], s_lens[l] + 7);
        cester_assert_int_le(s_perSegment[0][l], s_lens[l] + 19);
    }
)

CESTER_MAYBE_TEST(gouraudSegmentCostsItsSetup, polylinecost,
    for (int l = L16; l <= L48; l++) {
        cester_assert_int_ge(s_perSegment[1][l], 76);
        cester_assert_int_le(s_perSegment[1][l], 84);
    }
    for (int l = L96; l <= L128; l++) {
        cester_assert_int_ge(s_perSegment[1][l], s_lens[l] + 7);
        cester_assert_int_le(s_perSegment[1][l], s_lens[l] + 32);
    }
)

// 192 pixels in 8 segments instead of 1: 7 times about 13 cycles more when
// flat. The 24-pixel gouraud segments wait for their setup.
CESTER_MAYBE_TEST(splittingALine, polylinecost,
    cester_assert_int_ge(s_split[0][3] - s_split[0][0], 75);
    cester_assert_int_le(s_split[0][3] - s_split[0][0], 110);
    cester_assert_int_ge(s_split[1][3] - s_split[1][0], 370);
    cester_assert_int_le(s_split[1][3] - s_split[1][0], 415);
)
