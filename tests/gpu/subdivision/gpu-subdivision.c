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
 * The cracks left by dividing a polygon. Two triangles share the edge A-B. One
 * side is then divided at a point M of the edge, rounded to whole pixels, so M
 * can lie beside the straight line that the other side still draws. A pixel
 * that is drawn with both sides whole and left at the background afterwards is
 * a hole. Every slope up to 20 pixels is drawn, and some longer edges.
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
#define SIDE_A 0x0000f8
#define SIDE_B 0x00f800
#define FILLER 0xf80000
#define FILLER_PIXEL 0x7c00
#define REACH 20

// M is halfway or a quarter of the way from A to B, with X and Y rounded down
// or up. So it is up to three quarters of a pixel beside the edge in X and Y.
enum { HALF_DOWN, HALF_UP, QUARTER_DOWN, QUARTER_UP, POINTS };
enum { ONE_SIDE, ONE_SIDE_FILLED, BOTH_SIDES, BOTH_SIDES_FILLED, WAYS };
static const char *const s_pointNames[POINTS] = {"half, down", "half, up", "quarter, down", "quarter, up"};
static const char *const s_wayNames[WAYS] = {"one side", "one side + A,M,B", "both sides", "both sides + A,M,B"};

typedef struct {
    int x, y;
} Point;

typedef struct {
    uint16_t edges;      // edges drawn
    uint16_t holed;      // edges with a hole
    uint16_t most;       // most holes on one edge
    uint16_t thickest;   // the smaller of a hole's width and height
    uint16_t fillerSeen; // edges where the triangle A,M,B is visible
    uint32_t holes;
} Stats;
// [0] M is exactly on the edge, [1] it is not.
static Stats s_small[POINTS][WAYS][2];
static Stats s_large[POINTS][WAYS][2];
// Edges with holes and holes in all, for the short edges, and the thickest hole.
static const uint16_t s_holed[POINTS][3] = {{383, 1696, 1}, {64, 174, 1}, {496, 2371, 2}, {94, 262, 1}};
static unsigned s_openControls;  // an undivided pair with a gap in a row
static unsigned s_controls;
static uint16_t s_whole[256 * 256];
static uint16_t s_now[256 * 256];
static int s_interruptsWereEnabled, s_v0, s_timeoutIsSeen;

static void triangle(uint32_t c, Point a, Point b, Point d) {
    gpuWaitFor(0x10000000);
    GPU_DATA = 0x20000000 | c;
    GPU_DATA = gpuXY(a.x, a.y);
    GPU_DATA = gpuXY(b.x, b.y);
    GPU_DATA = gpuXY(d.x, d.y);
}

static void clear(int size) {
    gpuWaitIdle();
    GPU_DATA = 0x02000000;
    GPU_DATA = 0;
    GPU_DATA = gpuXY(size, size);
}

static unsigned run(const uint16_t *whole, int i, int step, int size) {
    // Holes in a row through i, in one direction and the other.
    unsigned n = 1;
    for (int k = i + step; k < size * size && whole[k] && !s_now[k]; k += step) n++;
    for (int k = i - step; k >= 0 && whole[k] && !s_now[k]; k -= step) n++;
    return n;
}


static void edge(int dx, int dy, int size, int reach, Stats (*stats)[WAYS][2]) {
    int longest = dx > 0 ? dx : -dx;
    if (dy > longest) longest = dy;
    if (-dy > longest) longest = -dy;
    Point a = {size / 2 - dx / 2, size / 2 - dy / 2};
    Point b = {a.x + dx, a.y + dy};
    Point c = {size / 2 - dy * reach / longest, size / 2 + dx * reach / longest};
    Point d = {size / 2 + dy * reach / longest, size / 2 - dx * reach / longest};
    clear(size);
    triangle(SIDE_A, a, b, c);
    triangle(SIDE_B, a, b, d);
    gpuRead(0, 0, size, size, s_whole);
    // Every row of an undivided pair is one run of pixels.
    s_controls++;
    for (int y = 0; y < size; y++) {
        const uint32_t *w = (const uint32_t *)&s_whole[y * size];
        unsigned starts = 0;
        uint16_t last = 0;
        for (int x = 0; x < size / 2; x++) {
            if (!w[x] && !last) continue;
            uint16_t l = w[x] & 0xffff;
            uint16_t r = w[x] >> 16;
            starts += (l && !last) + (r && !l);
            last = r;
        }
        if (starts > 1) {
            s_openControls++;
            break;
        }
    }
    for (int p = 0; p < POINTS; p++) {
        int shift = p < QUARTER_DOWN ? 1 : 2;
        int mask = (1 << shift) - 1;
        int up = p == HALF_UP || p == QUARTER_UP ? mask : 0;
        Point m = {a.x + ((dx + up) >> shift), a.y + ((dy + up) >> shift)};
        int off = (dx & mask) || (dy & mask);
        for (int way = 0; way < WAYS; way++) {
            clear(size);
            if (way == BOTH_SIDES || way == BOTH_SIDES_FILLED) {
                triangle(SIDE_A, a, m, c);
                triangle(SIDE_A, m, b, c);
            } else {
                triangle(SIDE_A, a, b, c);
            }
            triangle(SIDE_B, a, m, d);
            triangle(SIDE_B, m, b, d);
            if (way == ONE_SIDE_FILLED || way == BOTH_SIDES_FILLED) triangle(FILLER, a, m, b);
            gpuRead(0, 0, size, size, s_now);
            Stats *s = &stats[p][way][off];
            unsigned holes = 0;
            unsigned filler = 0;
            const uint32_t *w = (const uint32_t *)s_whole;
            const uint32_t *n = (const uint32_t *)s_now;
            for (int i = 0; i < size * size / 2; i++) {
                if (w[i] == n[i]) continue;
                for (int k = i * 2; k < i * 2 + 2; k++) {
                    if (s_now[k] == FILLER_PIXEL) filler++;
                    if (!s_whole[k] || s_now[k]) continue;
                    holes++;
                    unsigned wide = run(s_whole, k, 1, size);
                    unsigned high = run(s_whole, k, size, size);
                    if (high < wide) wide = high;
                    if (wide > s->thickest) s->thickest = wide;
                }
            }
            s->edges++;
            s->holes += holes;
            if (holes) s->holed++;
            if (holes > s->most) s->most = holes;
            if (filler) s->fillerSeen++;
        }
    }
}

static void print(const char *name, Stats (*stats)[WAYS][2]) {
    for (int p = 0; p < POINTS; p++) {
        for (int way = 0; way < WAYS; way++) {
            for (int off = 0; off < 2; off++) {
                const Stats *s = &stats[p][way][off];
                ramsyscall_printf("RESULT %s, %s, M %s the edge, %s: edges=%d holed=%d holes=%d most=%d thickest=%d filler=%d\n",
                                  name, s_pointNames[p], off ? "beside" : "on", s_wayNames[way], s->edges, s->holed,
                                  s->holes, s->most, s->thickest, s->fillerSeen);
            }
        }
    }
}
)

CESTER_BEFORE_ALL(subdivision,
    s_interruptsWereEnabled = enterCriticalSection();
    GPU_STATUS = 0x00000000;
    s_v0 = (GPU_STATUS & 0x2000) == 0;
    gpuBasicSetup();
    s_timeoutIsSeen = gpuTimeoutIsSeen();
    for (int dx = 0; dx <= REACH; dx++) {
        ramsyscall_printf("RUN dx=%d\n", dx);
        for (int dy = -REACH; dy <= REACH; dy++) {
            if (dx || dy) edge(dx, dy, 64, 24, s_small);
        }
    }
    print("small", s_small);
    ramsyscall_printf("RUN large\n");
    for (int i = 0; i < 48; i++) edge(3 + i * 77 % 225, i * 103 % 449 - 224, 256, 14, s_large);
    print("large", s_large);
    ramsyscall_printf("END v0=%d controls=%d open=%d timeouts=%d reads=%d\n", s_v0, s_controls, s_openControls,
                      g_gpuTimeouts, g_gpuReads);
)

CESTER_AFTER_ALL(subdivision,
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(noTimeouts, subdivision,
    cester_assert_int_eq(1, s_timeoutIsSeen);
    cester_assert_uint_eq(0, g_gpuTimeouts);
    cester_assert_uint_eq(s_controls * (1 + POINTS * WAYS), g_gpuReads);
)

CESTER_TEST(undividedPairsHaveNoGap, subdivision,
    cester_assert_uint_eq((REACH + 1) * (REACH * 2 + 1) - 1 + 48, s_controls);
    cester_assert_uint_eq(0, s_openControls);
)

// A point exactly on the edge, or one that both sides use, leaves no hole.
// Neither does the triangle A,M,B, whether or not the other side is divided.
CESTER_TEST(noHolesWithASharedPointOrAFiller, subdivision,
    for (int p = 0; p < POINTS; p++) {
        cester_assert_uint_ge(s_small[p][ONE_SIDE][0].edges, 50);
        cester_assert_uint_eq(0, s_small[p][ONE_SIDE][0].holes);
        cester_assert_uint_eq(0, s_large[p][ONE_SIDE][0].holes);
        for (int way = ONE_SIDE_FILLED; way < WAYS; way++) {
            for (int off = 0; off < 2; off++) {
                cester_assert_uint_eq(0, s_small[p][way][off].holes);
                cester_assert_uint_eq(0, s_large[p][way][off].holes);
            }
        }
    }
)

// A point beside the edge that only one side uses leaves holes. They are one
// pixel thick, or two with M rounded down by up to three quarters of a pixel.
CESTER_TEST(aPointBesideTheEdgeLeavesHoles, subdivision,
    for (int p = 0; p < POINTS; p++) {
        cester_assert_uint_eq(s_holed[p][0], s_small[p][ONE_SIDE][1].holed);
        cester_assert_uint_eq(s_holed[p][1], s_small[p][ONE_SIDE][1].holes);
        cester_assert_uint_eq(s_holed[p][2], s_small[p][ONE_SIDE][1].thickest);
        cester_assert_uint_ge(s_large[p][ONE_SIDE][1].holed, 1);
        cester_assert_uint_eq(s_holed[p][2], s_large[p][ONE_SIDE][1].thickest);
    }
)

// With both sides divided at M the triangle A,M,B covers pixels of one of them.
CESTER_TEST(fillerIsVisible, subdivision,
    for (int p = 0; p < POINTS; p++) {
        cester_assert_uint_ge(s_small[p][BOTH_SIDES_FILLED][1].fillerSeen, 100);
        cester_assert_uint_eq(0, s_small[p][BOTH_SIDES_FILLED][0].fillerSeen);
    }
)
