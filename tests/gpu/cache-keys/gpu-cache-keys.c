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
 * What the texture cache goes by. Each case draws one full cache block, turns
 * its texels from OLD to NEW with GP0(02h), which flushes nothing, does
 * something in between, and draws the same VRAM again. A pixel that shows OLD
 * came from the cache. The texel words and the CLUT are chosen so that OLD, NEW
 * and OTHER come out as the same color at 4bpp, 8bpp and 15bpp. All draws are
 * done before anything is read back, as GP0(C0h) flushes the texture cache.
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
#define OLD 0x1111
#define NEW 0x2222
#define OTHER 0x3333
#define TEX_X 640
#define OTHER_X 832
#define CLUT_Y 490
#define OUT_X 300
#define OUT_Y 400
#define SCRATCH_X 400

enum { D4, D8, D15 };
enum {
    NOTHING, CLEAR, ENV, RESET, E1_PAGE, E1_DEPTH, E1_PAGE_Y, E1_REST, DRAW_SAME, DRAW_PAGE, DRAW_DEPTH, QUAD_SAME,
    QUAD_PAGE, CULLED_QUAD, FAR_COPY, MIDDLES
};
static const char *const s_middles[MIDDLES] = {
    "nothing", "GP0(01h)", "E1h-E6h", "GP1(00h)", "E1h-page", "E1h-depth", "E1h-page-y", "E1h-rest", "draw-same", "draw-page", "draw-depth",
    "quad-same", "quad-page", "culled-quad", "80h-far",
};
// How the second draw gets at the texels: the same page, a page further left
// with a larger U, or another page with the same U and V and other texels.
enum { SAME, ALIAS, ELSEWHERE };
static const char *const s_ways[] = {"same", "alias", "elsewhere"};
static const uint8_t s_bpp[3] = {4, 8, 15};
static const uint8_t s_w[3] = {64, 64, 32};
static const uint8_t s_h[3] = {64, 32, 32};

static uint16_t s_stale[3][3][MIDDLES][3];
static unsigned s_mixed;
static unsigned s_badFirst;
static unsigned s_cases;
static uint32_t s_resetStat;
static int s_interruptsWereEnabled;

static void e1(int x, int depth) { GPU_DATA = 0xe1000400 | (depth << 7) | (x / 64); }

static void rect(int texX, int depth, int uv, int x, int w, int h) {
    e1(texX, depth);
    GPU_DATA = 0x65808080;
    GPU_DATA = gpuXY(x, OUT_Y);
    GPU_DATA = ((CLUT_Y << 6) << 16) | uv;
    GPU_DATA = gpuXY(w, h);
    gpuWaitIdle();
}

// One row, w pixels wide around SCRATCH_X, from V=64.
static void quad(int texX, int depth, int w) {
    int l = w > 1023 ? -w / 2 : SCRATCH_X;
    GPU_DATA = 0x2d808080;
    GPU_DATA = gpuXY(l, OUT_Y);
    GPU_DATA = ((CLUT_Y << 6) << 16) | (64 << 8);
    GPU_DATA = gpuXY(l + w, OUT_Y);
    GPU_DATA = (((depth << 7) | (texX / 64)) << 16) | (64 << 8) | 2;
    GPU_DATA = gpuXY(l, OUT_Y + 1);
    GPU_DATA = 64 << 8;
    GPU_DATA = gpuXY(l + w, OUT_Y + 1);
    GPU_DATA = (64 << 8) | 2;
    gpuWaitIdle();
}

static void fill(int x, uint16_t c) {
    GPU_DATA = 0x02000000 | ((c & 0x1f) << 3) | ((c & 0x3e0) << 6) | ((c & 0x7c00) << 9);
    GPU_DATA = gpuXY(x, 0);
    GPU_DATA = gpuXY(64, 64);
    gpuWaitIdle();
}

static void environment(void) {
    GPU_DATA = 0xe3000000;
    GPU_DATA = 0xe4000000 | 1023 | (511 << 10);
    GPU_DATA = 0xe5000000;
    GPU_DATA = 0xe2000000;
    GPU_DATA = 0xe6000000;
}

static void middle(int what, int d) {
    int other = d == D15 ? D8 : D15;
    switch (what) {
        case CLEAR:
            GPU_DATA = 0x01000000;
            break;
        case ENV:
            environment();
            break;
        case RESET:
            GPU_STATUS = 0x00000000;
            gpuWaitIdle();
            s_resetStat = GPU_STATUS;
            GPU_STATUS = 0x04000001;
            environment();
            break;
        case E1_PAGE:
            e1(OTHER_X, d);
            break;
        case E1_DEPTH:
            e1(TEX_X, other);
            break;
        case E1_PAGE_Y:
            GPU_DATA = 0xe1000410 | (d << 7) | (TEX_X / 64);
            break;
        case E1_REST:
            // Blend mode and dithering.
            GPU_DATA = 0xe1000660 | (d << 7) | (TEX_X / 64);
            break;
        // From another block, so these take over cache entry 0 if nothing is flushed.
        case DRAW_SAME:
            rect(TEX_X, d, 64 << 8, SCRATCH_X, 2, 1);
            break;
        case DRAW_PAGE:
            rect(OTHER_X, d, 64 << 8, SCRATCH_X, 2, 1);
            break;
        case DRAW_DEPTH:
            rect(TEX_X, other, 64 << 8, SCRATCH_X, 2, 1);
            break;
        case QUAD_SAME:
            quad(TEX_X, d, 2);
            break;
        case QUAD_PAGE:
            quad(OTHER_X, d, 2);
            break;
        case CULLED_QUAD:
            quad(OTHER_X, d, 1100);
            break;
        case FAR_COPY:
            GPU_DATA = 0x80000000;
            GPU_DATA = gpuXY(0, 100);
            GPU_DATA = gpuXY(0, 200);
            GPU_DATA = gpuXY(16, 1);
            break;
    }
    gpuWaitIdle();
}

// At 4bpp in texture page 0, GP0(E1h) is the same before and after GP1(00h), so
// only the reset itself can flush. Nothing else writes GP0(E1h) here.
static uint16_t s_page0[3];
static unsigned s_page0BadFirst;
static unsigned s_page0Other;
static void runPage0(int what) {
    static uint16_t px[64 * 64];
    fill(0, OLD);
    GPU_DATA = 0xe1000000;
    GPU_DATA = 0x01000000;
    for (int i = 0; i < 2; i++) {
        GPU_DATA = 0x65808080;
        GPU_DATA = gpuXY(OUT_X + 128 * i, OUT_Y);
        GPU_DATA = (CLUT_Y << 6) << 16;
        GPU_DATA = gpuXY(64, 64);
        gpuWaitIdle();
        if (i == 1) break;
        fill(0, NEW);
        if (what == 1) GPU_STATUS = 0x00000000;
        if (what == 2) GPU_STATUS = 0x01000000;
        GPU_STATUS = 0x04000001;
        environment();
        gpuWaitIdle();
    }
    s_cases++;
    gpuRead(OUT_X, OUT_Y, 64, 64, px);
    for (int i = 0; i < 64 * 64; i++) s_page0BadFirst += px[i] != OLD;
    gpuRead(OUT_X + 128, OUT_Y, 64, 64, px);
    int stale = 0;
    int fresh = 0;
    for (int i = 0; i < 64 * 64; i++) {
        stale += px[i] == OLD;
        fresh += px[i] == NEW;
    }
    s_page0[what] = stale;
    s_page0Other += 64 * 64 - stale - fresh;
    ramsyscall_printf("RESULT page 0, 4bpp, %s: stale=%d fresh=%d of 4096 badFirst=%u\n",
                      what == 0 ? "nothing" : what == 1 ? "GP1(00h)" : "GP1(01h)", stale, fresh, s_page0BadFirst);
}

static void run(int d1, int d2, int what, int way) {
    static uint16_t first[64 * 64];
    static uint16_t second[64 * 64];
    uint32_t map[8];
    int w = s_w[d2];
    int h = s_h[d2];
    fill(TEX_X, OLD);
    fill(OTHER_X, OTHER);
    GPU_DATA = 0x01000000;
    gpuWaitIdle();
    rect(TEX_X, d1, 0, OUT_X, s_w[d1], s_h[d1]);
    fill(TEX_X, NEW);
    middle(what, d1);
    int texX = way == ELSEWHERE ? OTHER_X : way == ALIAS ? TEX_X - 64 : TEX_X;
    int u = way == ALIAS ? (d2 == D8 ? 128 : 64) : 0;
    rect(texX, d2, u, OUT_X + 128, w, h);
    gpuRead(OUT_X, OUT_Y, s_w[d1], s_h[d1], first);
    gpuRead(OUT_X + 128, OUT_Y, w, h, second);
    for (int i = 0; i < s_w[d1] * s_h[d1]; i++) s_badFirst += first[i] != OLD;
    for (int i = 0; i < 8; i++) map[i] = 0;
    uint16_t want = way == ELSEWHERE ? OTHER : NEW;
    int perEntry = d2 == D4 ? 16 : d2 == D8 ? 8 : 4;
    int stale = 0;
    int entries = 0;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x += perEntry, entries++) {
            int old = 0;
            int fresh = 0;
            for (int i = 0; i < perEntry; i++) {
                old += second[y * w + x + i] == OLD;
                fresh += second[y * w + x + i] == want;
            }
            if (old == perEntry) {
                stale++;
                map[entries >> 5] |= 1u << (entries & 31);
            } else if (fresh != perEntry) {
                s_mixed++;
            }
        }
    }
    s_stale[d1][d2][what][way] = stale;
    s_cases++;
    ramsyscall_printf("RESULT %dbpp %s %dbpp %s: stale=%d of %d map=%08x %08x %08x %08x %08x %08x %08x %08x px=%04x\n",
                      s_bpp[d1], s_middles[what], s_bpp[d2], s_ways[way], stale, entries, map[0], map[1], map[2],
                      map[3], map[4], map[5], map[6], map[7], second[0]);
}
)

CESTER_BEFORE_ALL(cachekeys,
    static uint16_t clut[256];
    s_interruptsWereEnabled = enterCriticalSection();
    gpuBasicSetup();
    ramsyscall_printf("GPUSTAT %08x\n", GPU_STATUS);
    for (int i = 0; i < 4; i++) clut[i] = clut[i * 0x11] = i * 0x1111;
    gpuUpload(0, CLUT_Y, 256, 1, clut, 0);
    for (int d = 0; d < 3; d++) {
        for (int m = 0; m < MIDDLES; m++) run(d, d, m, SAME);
    }
    for (int a = 0; a < 3; a++) {
        for (int b = 0; b < 3; b++) {
            if (a != b) run(a, b, NOTHING, SAME);
        }
    }
    for (int d = 0; d < 3; d++) {
        if (d != D4) run(d, d, NOTHING, ALIAS);
        run(d, d, NOTHING, ELSEWHERE);
    }
    for (int i = 0; i < 3; i++) runPage0(i);
    ramsyscall_printf("RESULT GPUSTAT after GP1(00h) %08x mixed=%u badFirst=%u\n", s_resetStat, s_mixed, s_badFirst);
)

CESTER_AFTER_ALL(cachekeys,
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(everyCaseRan, cachekeys,
    cester_assert_uint_eq(0, g_gpuTimeouts);
    cester_assert_uint_eq(2 * s_cases, g_gpuReads);
    cester_assert_uint_eq(0, s_badFirst);
    // Every pixel of a second draw is the old or the new color, and a cache entry is all one or the other.
    cester_assert_uint_eq(0, s_mixed);
    cester_assert_uint_eq(0, s_page0Other);
    cester_assert_uint_eq(0x14800000, s_resetStat & ~0x2000);
)

CESTER_TEST(flushedTexelsAreNew, cachekeys,
    for (int d = 0; d < 3; d++) {
        cester_assert_uint_eq(0, s_stale[d][d][CLEAR][SAME]);
        cester_assert_uint_eq(0, s_stale[d][d][FAR_COPY][SAME]);
        // Both of these select another texture page. ALIAS isn't run at 4bpp, where U can't reach that far.
        if (d != D4) cester_assert_uint_eq(0, s_stale[d][d][NOTHING][ALIAS]);
        cester_assert_uint_eq(0, s_stale[d][d][NOTHING][ELSEWHERE]);
    }
)

CESTER_MAYBE_TEST(fullBlockIsCached, cachekeys,
    for (int d = 0; d < 3; d++) cester_assert_uint_eq(256, s_stale[d][d][NOTHING][SAME]);
)

// Another texture page flushes the cache, even when nothing is drawn from it and
// the page is changed back. So does a change between 4bpp and the other two
// depths. 8bpp and 15bpp share what is cached.
CESTER_MAYBE_TEST(pageAndDepthFlush, cachekeys,
    int flushing[5] = {E1_PAGE, E1_PAGE_Y, DRAW_PAGE, QUAD_PAGE, CULLED_QUAD};
    for (int d = 0; d < 3; d++) {
        for (int i = 0; i < 5; i++) cester_assert_uint_eq(0, s_stale[d][d][flushing[i]][SAME]);
        cester_assert_uint_eq(256, s_stale[d][d][ENV][SAME]);
        cester_assert_uint_eq(256, s_stale[d][d][E1_REST][SAME]);
        cester_assert_uint_eq(255, s_stale[d][d][DRAW_SAME][SAME]);
        cester_assert_uint_eq(255, s_stale[d][d][QUAD_SAME][SAME]);
        cester_assert_uint_eq((d == D4 ? 0 : 256), s_stale[d][d][E1_DEPTH][SAME]);
        cester_assert_uint_eq((d == D4 ? 0 : 255), s_stale[d][d][DRAW_DEPTH][SAME]);
    }
    cester_assert_uint_eq(0, s_stale[D4][D8][NOTHING][SAME]);
    cester_assert_uint_eq(0, s_stale[D4][D15][NOTHING][SAME]);
    cester_assert_uint_eq(0, s_stale[D8][D4][NOTHING][SAME]);
    cester_assert_uint_eq(0, s_stale[D15][D4][NOTHING][SAME]);
    cester_assert_uint_eq(256, s_stale[D8][D15][NOTHING][SAME]);
    cester_assert_uint_eq(256, s_stale[D15][D8][NOTHING][SAME]);
)

// GP1(00h) flushes the cache by itself, GP1(01h) does not.
CESTER_MAYBE_TEST(resetFlushes, cachekeys,
    cester_assert_uint_eq(0, s_page0BadFirst);
    cester_assert_uint_eq(4096, s_page0[0]);
    cester_assert_uint_eq(0, s_page0[1]);
    cester_assert_uint_eq(4096, s_page0[2]);
)
