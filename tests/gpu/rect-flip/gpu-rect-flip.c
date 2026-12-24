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
 * Unflipped rectangles are also drawn at 4bpp, 8bpp and 15bpp from even and odd
 * U and with even and odd widths, with an empty texture cache and with the
 * texels in the cache.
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

// Texture pages for the depth arms: 64 texels wide. At 4bpp a texel holds the
// low digit of its U in even rows and the high digit in odd rows.
#define TEXV 2
#define ROWS 4
#define BACK 0x7bde
#define DEPTHCLUT 480
static const uint8_t s_depthPage[3] = {11, 12, 13};
static const uint8_t s_lineTexels[3] = {16, 8, 4};  // texels in a cache line
static const uint8_t s_u0[] = {0, 1, 2, 7, 8, 9, 15, 17};
static const uint8_t s_widths[] = {1, 2, 3, 7, 8, 15, 17, 24, 33};
#define NU0 (sizeof(s_u0) / sizeof(s_u0[0]))
#define NWIDTHS (sizeof(s_widths) / sizeof(s_widths[0]))
enum { CACHED_WIDTH = 24 };
typedef struct {
    int pixels;  // pixels looked at
    int same;    // texel U where U is expected
    int left;    // texel U-1 where U is a multiple of the line width
    int other;
    int beyond;  // pixels right of the rectangle that changed
} Counts;
static Counts s_cold[3][2];    // by depth, by parity of the start U, all widths
static Counts s_cached[3][2];  // by depth, by parity of the start U
static int s_expectLeft[2][3][2];
static unsigned s_depthReads;
static uint16_t s_row[64 * ROWS];

static uint16_t depthTexel(int depth, int u, int y) {
    if (depth == 0) return 0x4000 | ((y & 1) ? u >> 4 : u & 15);
    return 0x4000 | u;
}

static void depthTextures(void) {
    for (int depth = 0; depth < 3; depth++) {
        for (int y = TEXV; y < TEXV + ROWS; y++) {
            int per = 4 >> depth;
            for (int i = 0; i < 64 / per; i++) {
                uint16_t w = 0;
                if (depth == 2) {
                    w = depthTexel(2, i, y);
                } else {
                    for (int j = 0; j < per; j++) w |= (depthTexel(depth, i * per + j, y) & 0xff) << (j * 16 / per);
                }
                s_row[i] = w;
            }
            gpuUpload(s_depthPage[depth] * 64, y, 64 / per, 1, s_row, 0);
        }
    }
}

static void flatRect(int x, int y, int w, int h) {
    GPU_DATA = 0x60000000 | 0xf078f0;
    GPU_DATA = gpuXY(x, y);
    GPU_DATA = gpuXY(w, h);
}

static void depthDraw(int depth, int x, int u, int w) {
    GPU_DATA = 0xe1000400 | (depth << 7) | s_depthPage[depth];
    GPU_DATA = 0x65808080;
    GPU_DATA = gpuXY(x, OY);
    GPU_DATA = (DEPTHCLUT << 22) | (TEXV << 8) | u;
    GPU_DATA = gpuXY(w, ROWS);
}

static void depthRun(int depth, int cached, int x, int u0, int w) {
    Counts *c = cached ? &s_cached[depth][u0 & 1] : &s_cold[depth][u0 & 1];
    gpuUpload(0, OY, 64, ROWS, 0, BACK);
    GPU_DATA = 0x01000000;
    depthDraw(depth, x, u0, w);
    if (cached) {
        // Overwriting the texture with a flat rectangle leaves the cache as it
        // is, so only cached texels can come out of the second draw.
        flatRect(s_depthPage[depth] * 64, 0, 64, 16);
        flatRect(0, OY, 64, ROWS);
        depthDraw(depth, x, u0, w);
    }
    gpuWaitIdle();
    gpuRead(0, OY, 64, ROWS, s_row);
    s_depthReads++;
    uint16_t back = s_row[0];
    int wrong = 0;
    for (int y = 0; y < ROWS; y++) {
        for (int i = 0; i < w; i++) {
            uint16_t p = s_row[y * 64 + x + i];
            int u = u0 + i;
            int left = (u0 & 1) && i && (u % s_lineTexels[depth]) == 0;
            s_expectLeft[cached][depth][u0 & 1] += left;
            c->pixels++;
            if (p == depthTexel(depth, left ? u - 1 : u, y)) {
                if (left) c->left++; else c->same++;
            } else {
                c->other++;
                wrong++;
            }
        }
        for (int i = x + w; i < 64; i++) c->beyond += s_row[y * 64 + i] != back;
    }
    if (wrong) ramsyscall_printf("WRONG depth %d cached %d x %d U0 %d width %d: %d\n", depth, cached, x, u0, w, wrong);
    if (cached) depthTextures();
}

static void depthArms(void) {
    for (int i = 0; i < 64; i++) s_row[i] = 0x4000 | i;
    gpuUpload(0, DEPTHCLUT, 64, 1, s_row, 0);
    depthTextures();
    for (int depth = 0; depth < 3; depth++) {
        for (unsigned u = 0; u < NU0; u++) {
            for (int x = 16; x < 18; x++) {
                for (unsigned w = 0; w < NWIDTHS; w++) depthRun(depth, 0, x, s_u0[u], s_widths[w]);
                depthRun(depth, 1, x, s_u0[u], CACHED_WIDTH);
            }
        }
        for (int odd = 0; odd < 2; odd++) {
            Counts *c = &s_cold[depth][odd];
            Counts *h = &s_cached[depth][odd];
            ramsyscall_printf("DEPTH %d odd %d: empty %d same %d left %d other %d beyond %d, cached %d same %d left %d other %d\n",
                              depth, odd, c->pixels, c->same, c->left, c->other, c->beyond, h->pixels, h->same, h->left, h->other);
        }
    }
}

// Rows of 24 pixels from an odd U0, 4bpp and 8bpp, with a texture window of
// 8 texels or with the first columns cut off by the drawing area.
#define PAIRS 24
enum { WINDOW, CLIP1, CLIP7, PAIR_ARMS };
static uint8_t s_pairs[2][PAIR_ARMS][PAIRS];
static const uint8_t s_pairsU0[PAIR_ARMS] = {1, 15, 1};
static const uint8_t s_pairsClip[PAIR_ARMS] = {0, 1, 7};

static void pairArms(void) {
    for (int depth = 0; depth < 2; depth++) {
        for (int arm = 0; arm < PAIR_ARMS; arm++) {
            gpuUpload(0, OY, 64, ROWS, 0, BACK);
            GPU_DATA = 0x01000000;
            GPU_DATA = 0xe2000000 | (arm == WINDOW ? 0x1f : 0);
            GPU_DATA = 0xe3000000 | (OY << 10) | s_pairsClip[arm];
            depthDraw(depth, 0, s_pairsU0[arm], PAIRS);
            gpuWaitIdle();
            GPU_DATA = 0xe2000000;
            GPU_DATA = 0xe3000000;
            gpuRead(0, OY, 64, ROWS, s_row);
            s_depthReads++;
            ramsyscall_printf("PAIRS depth %d arm %d:", depth, arm);
            for (int i = 0; i < PAIRS; i++) {
                uint16_t p = s_row[i];
                int u = depth ? p & 63 : (p & 15) | ((s_row[64 + i] & 15) << 4);
                s_pairs[depth][arm][i] = p == BACK ? 0xff : u;
                ramsyscall_printf(" %d", s_pairs[depth][arm][i]);
            }
            ramsyscall_printf("\n");
        }
    }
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
    depthArms();
    pairArms();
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
    cester_assert_uint_eq((ARMS * STARTS) + 3 * NU0 * 2 * (NWIDTHS + 1) + 2 * PAIR_ARMS, g_gpuReads);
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

// From an even U0 every pixel is the texel of its own U, at every depth and
// width, odd widths included, and nothing is drawn past the width.
CESTER_TEST(evenStartIsExactAtEveryDepth, rectflip,
    for (int depth = 0; depth < 3; depth++) {
        Counts *c = &s_cold[depth][0];
        cester_assert_int_eq(3 * 2 * ROWS * 110, c->pixels);
        cester_assert_int_eq(c->pixels, c->same);
        cester_assert_int_eq(0, c->left);
        cester_assert_int_eq(0, c->beyond);
    }
)

// The same with the texels in the cache. Redux reads the overwritten texture.
CESTER_MAYBE_TEST(evenStartIsExactFromTheCache, rectflip,
    for (int depth = 0; depth < 3; depth++) {
        cester_assert_int_eq(3 * 2 * ROWS * CACHED_WIDTH, s_cached[depth][0].pixels);
        cester_assert_int_eq(s_cached[depth][0].pixels, s_cached[depth][0].same);
    }
)

// From an odd U0 the first texel of each cache line after the first pixel is
// replaced by the one before it: every 16 texels at 4bpp, 8 at 8bpp, 4 at
// 15bpp, with an empty cache and with the texels in the cache.
CESTER_MAYBE_TEST(oddStartRepeatsOneTexelPerCacheLine, rectflip,
    static const int cold[3] = {240, 504, 1024};
    static const int cached[3] = {56, 120, 240};
    for (int depth = 0; depth < 3; depth++) {
        Counts *c = &s_cold[depth][1];
        Counts *h = &s_cached[depth][1];
        cester_assert_int_eq(cold[depth], c->left);
        cester_assert_int_eq(s_expectLeft[0][depth][1], c->left);
        cester_assert_int_eq(0, c->other);
        cester_assert_int_eq(0, c->beyond);
        cester_assert_int_eq(cached[depth], h->left);
        cester_assert_int_eq(s_expectLeft[1][depth][1], h->left);
        cester_assert_int_eq(0, h->other);
    }
)

// The rule behind it: pixels are drawn in pairs, counted from the first column
// of the rectangle. The first pixel of a pair goes through the texture window.
// The second is the texel to its right, without the window, or the same texel
// when the next one is in another cache line. With a window of 8 texels that
// is texel 8 at 4bpp, which is outside of the window, and texel 7 at 8bpp.
CESTER_MAYBE_TEST(secondPixelSkipsTheWindow, rectflip,
    for (int i = 0; i < PAIRS; i++) {
        int u = (1 + i) & 7;
        cester_assert_int_eq(u ? u : 8, s_pairs[0][WINDOW][i]);
        cester_assert_int_eq(u ? u : 7, s_pairs[1][WINDOW][i]);
    }
)

// Columns outside of the drawing area count: a pair that the edge cuts in two
// still draws its second pixel as one.
CESTER_MAYBE_TEST(pairsStartAtTheUnclippedEdge, rectflip,
    for (int depth = 0; depth < 2; depth++) {
        for (int arm = CLIP1; arm < PAIR_ARMS; arm++) {
            for (int i = 0; i < PAIRS; i++) {
                int u = s_pairsU0[arm] + i;
                if (i && (u % s_lineTexels[depth]) == 0) u--;
                cester_assert_int_eq(i < s_pairsClip[arm] ? 0xff : u, s_pairs[depth][arm][i]);
            }
        }
    }
)
