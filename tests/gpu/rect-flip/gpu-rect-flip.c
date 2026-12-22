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
 * GP0(E1h).12 and .13, the X and Y flip of textured rectangles. The texel at
 * (u,v) encodes u and v, so an 8x8 raw rectangle read back shows which texels
 * it took. Even and odd start coordinates. The v2 GPU flips, the v0 GPU draws
 * the same as with both bits clear.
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
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
#define PAGE 10
#define OX 640
#define OY 300
#define W 8

enum { NOFLIP, XFLIP, YFLIP, XYFLIP, ARMS };
static const char *const s_arms[ARMS] = {"noflip", "xflip", "yflip", "xyflip"};
enum { STARTS = 4 };
static const uint8_t s_start[STARTS] = {8, 9, 14, 15};
static int8_t s_u[ARMS][STARTS][W];
static int8_t s_v[ARMS][STARTS][W];
static uint8_t s_match[ARMS][STARTS];  // pixels that are the texel (u of the column, v of the row)
static uint16_t s_page[ARMS][STARTS];   // GPUSTAT.0-10 after the draw
static uint16_t s_px[W * W];
static int s_v0;
static int s_interruptsWereEnabled;
static int s_timeoutIsSeen;

static int decode(uint16_t p, int field) {
    int d = (int)p - 0x21;
    if (d < 0 || d >= 32 * 32) return -1;
    return field ? ((d >> 5) & 0x1f) : (d & 0x1f);
}

static void run(int arm, int parity) {
    int U0 = s_start[parity];
    int V0 = U0;
    ramsyscall_printf("RUN %s U0=%d V0=%d\n", s_arms[arm], U0, V0);
    gpuUpload(OX, OY, 16, 16, 0, 0x7fff);
    uint32_t flip = ((arm == XFLIP || arm == XYFLIP) ? 0x1000 : 0) | ((arm == YFLIP || arm == XYFLIP) ? 0x2000 : 0);
    GPU_DATA = 0xe1000400 | flip | (2 << 7) | PAGE;  // 15bpp page
    GPU_DATA = 0x65808080;                            // raw textured rect
    GPU_DATA = gpuXY(OX, OY);
    GPU_DATA = (0 << 16) | (V0 << 8) | U0;  // clut (unused for 15bpp) + u,v
    GPU_DATA = gpuXY(W, W);
    gpuWaitIdle();
    s_page[arm][parity] = GPU_STATUS & 0x7ff;
    gpuRead(OX, OY, W, W, s_px);
    for (int i = 0; i < W; i++) {
        s_u[arm][parity][i] = decode(s_px[i], 0);         // row 0, u across columns
        s_v[arm][parity][i] = decode(s_px[i * W], 1);     // column 0, v down rows
    }
    for (int i = 0; i < W * W; i++) {
        s_match[arm][parity] +=
            decode(s_px[i], 0) == s_u[arm][parity][i % W] && decode(s_px[i], 1) == s_v[arm][parity][i / W];
    }
    ramsyscall_printf("MATCH %d/64 gpustat.0-10=%03x\n", s_match[arm][parity], s_page[arm][parity]);
    ramsyscall_printf("ROW0 u: %d %d %d %d %d %d %d %d\n", s_u[arm][parity][0], s_u[arm][parity][1],
                      s_u[arm][parity][2], s_u[arm][parity][3], s_u[arm][parity][4], s_u[arm][parity][5],
                      s_u[arm][parity][6], s_u[arm][parity][7]);
    ramsyscall_printf("COL0 v: %d %d %d %d %d %d %d %d\n", s_v[arm][parity][0], s_v[arm][parity][1],
                      s_v[arm][parity][2], s_v[arm][parity][3], s_v[arm][parity][4], s_v[arm][parity][5],
                      s_v[arm][parity][6], s_v[arm][parity][7]);
}

static void assertCounts(const int8_t *a, int start, int step) {
    for (int i = 0; i < W; i++) cester_assert_int_eq(start + i * step, a[i]);
}
)

CESTER_BEFORE_ALL(rectflip,
    s_interruptsWereEnabled = enterCriticalSection();
    GPU_STATUS = 0x00000000;
    s_v0 = (GPU_STATUS & 0x2000) == 0;
    gpuBasicSetup();
    s_timeoutIsSeen = gpuTimeoutIsSeen();
    {
        static uint16_t page[32];
        for (int v = 0; v < 32; v++) {
            for (int u = 0; u < 32; u++) page[u] = 0x21 + (v << 5) + u;
            gpuUpload(PAGE * 64, v, 32, 1, page, 0);
        }
    }
    ramsyscall_printf("GPUSTAT %08x v0=%d\n", GPU_STATUS, s_v0);
    for (int arm = 0; arm < ARMS; arm++)
        for (int p = 0; p < STARTS; p++) run(arm, p);
)

CESTER_AFTER_ALL(rectflip,
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

// Every wait ended, every read delivered its data, and a wait that cannot end
// is counted.
CESTER_TEST(noTimeouts, rectflip,
    cester_assert_int_eq(1, s_timeoutIsSeen);
    cester_assert_uint_eq(0, g_gpuTimeouts);
    cester_assert_uint_eq((ARMS * STARTS), g_gpuReads);
)

// All 64 pixels are texels, u depends on the column only and v on the row only,
// and the GP0(E1h) that carries the flip bits took effect.
CESTER_TEST(everyPixelIsATexel, rectflip,
    for (int arm = 0; arm < ARMS; arm++) {
        for (int p = 0; p < STARTS; p++) {
            cester_assert_uint_eq(64, s_match[arm][p]);
            cester_assert_uint_eq((0x500 | PAGE), s_page[arm][p]);
        }
    }
)

// From an odd U0 the first texel of each group of four is replaced by the one
// before it: 9 10 11 11 13 14 15 15. The upload before each draw has emptied
// the texture cache. Redux counts straight up.
CESTER_MAYBE_TEST(oddStartRepeatsTexels, rectflip,
    for (int p = 0; p < STARTS; p++) {
        if (!(s_start[p] & 1)) continue;
        for (int i = 0; i < W; i++) {
            int u = s_start[p] + i;
            cester_assert_int_eq(((u & 3) ? u : u - 1), s_u[NOFLIP][p][i]);
        }
    }
)

// U from an odd start is in oddStartRepeatsTexels.
CESTER_TEST(noFlipCountsUp, rectflip,
    for (int p = 0; p < STARTS; p++) {
        if (!(s_start[p] & 1)) assertCounts(s_u[NOFLIP][p], s_start[p], 1);
        assertCounts(s_v[NOFLIP][p], s_start[p], 1);
    }
)

// v2: X flip starts at U0 | 1 and counts down, Y flip starts at V0 and counts
// down, and neither changes the other axis. v0: as without flip. Redux does
// not flip.
CESTER_MAYBE_TEST(flipMatchesGpuVersion, rectflip,
    for (int arm = XFLIP; arm < ARMS; arm++) {
        for (int p = 0; p < STARTS; p++) {
            if (!s_v0 && arm != YFLIP) {
                assertCounts(s_u[arm][p], s_start[p] | 1, -1);
            } else {
                for (int i = 0; i < W; i++) cester_assert_int_eq(s_u[NOFLIP][p][i], s_u[arm][p][i]);
            }
            assertCounts(s_v[arm][p], s_start[p], !s_v0 && arm != XFLIP ? -1 : 1);
        }
    }
)
