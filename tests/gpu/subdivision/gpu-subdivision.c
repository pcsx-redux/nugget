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
 * of them is then divided at a point M of the edge, rounded to whole pixels, so
 * M can lie beside the straight line that the other one still draws. A pixel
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

#include "common/hardware/counters.h"
#include "common/hardware/irq.h"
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
#define SIDE_A 0x0000f8
#define SIDE_B 0x00f800
#define FILLER 0xf80000
#define FILLER_PIXEL 0x7c00
#define REACH 20

// M is halfway or a quarter of the way from A to B, with X and Y rounded down
// or up. So it is up to three quarters of a pixel beside the edge in X and Y.
enum { HALF_DOWN, HALF_UP, QUARTER_DOWN, QUARTER_UP, POINTS };
// Which triangle is divided: the one on the left of A-B, with A at the left or
// at the top and seen from A, the one on the right, or both.
enum { LEFT, LEFT_FILLED, RIGHT, RIGHT_FILLED, BOTH, BOTH_FILLED, WAYS };
static const char *const s_pointNames[POINTS] = {"half, down", "half, up", "quarter, down", "quarter, up"};
static const char *const s_wayNames[WAYS] = {"left", "left + A,M,B", "right", "right + A,M,B", "both", "both + A,M,B"};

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
// Last index 0: M is exactly on the edge. 1: it lies on the side of the undivided
// triangle. 2: it lies on the side of the divided one. With both divided, 1 is
// the right and 2 the left side.
enum { ON_THE_EDGE, TOWARDS_WHOLE, TOWARDS_DIVIDED, PLACES };
static const char *const s_placeNames[PLACES] = {"on the edge", "towards the whole", "towards the divided"};
static Stats s_small[POINTS][WAYS][PLACES];
static Stats s_large[POINTS][WAYS][PLACES];
// Edges with holes and holes in all, for the short edges, and the thickest hole.
static const uint16_t s_holed[POINTS][2][3] = {{{383, 1696, 1}, {145, 541, 1}}, {{64, 174, 1}, {307, 1119, 1}},
                                               {{496, 2371, 2}, {173, 628, 1}}, {{94, 262, 1}, {435, 1690, 2}}};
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

static void edge(int dx, int dy, int size, int reach, Stats (*stats)[WAYS][PLACES]) {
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
        int cross = dx * (m.y - a.y) - dy * (m.x - a.x);
        for (int way = 0; way < WAYS; way++) {
            int right = way == RIGHT || way == RIGHT_FILLED;
            int place = !cross ? ON_THE_EDGE : (cross > 0) == right ? TOWARDS_DIVIDED : TOWARDS_WHOLE;
            clear(size);
            if (way >= RIGHT) {
                triangle(SIDE_A, a, m, c);
                triangle(SIDE_A, m, b, c);
            } else {
                triangle(SIDE_A, a, b, c);
            }
            if (!right) {
                triangle(SIDE_B, a, m, d);
                triangle(SIDE_B, m, b, d);
            } else {
                triangle(SIDE_B, a, b, d);
            }
            if (way & 1) triangle(FILLER, a, m, b);
            gpuRead(0, 0, size, size, s_now);
            Stats *s = &stats[p][way][place];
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

static void print(const char *name, Stats (*stats)[WAYS][PLACES]) {
    for (int p = 0; p < POINTS; p++) {
        for (int way = 0; way < WAYS; way++) {
            for (int place = 0; place < PLACES; place++) {
                const Stats *s = &stats[p][way][place];
                ramsyscall_printf("RESULT %s, %s, divided %s, M %s: edges=%d holed=%d holes=%d most=%d thickest=%d filler=%d\n",
                                  name, s_pointNames[p], s_wayNames[way], s_placeNames[place], s->edges, s->holed,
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

// There is no hole if the point is exactly on the edge or on the side of the
// undivided triangle, or if both triangles use it. The triangle A,M,B closes
// all holes, whether or not the other side is divided.
CESTER_TEST(noHolesWithASharedPointOrAFiller, subdivision,
    for (int p = 0; p < POINTS; p++) {
        for (int way = 0; way < WAYS; way++) {
            for (int place = 0; place < PLACES; place++) {
                if (place == TOWARDS_DIVIDED && (way == LEFT || way == RIGHT)) continue;
                cester_assert_uint_ge(s_small[p][way][place].edges, 50);
                cester_assert_uint_eq(0, s_small[p][way][place].holes);
                cester_assert_uint_eq(0, s_large[p][way][place].holes);
            }
        }
    }
)

// A point on the side of the divided triangle leaves holes. They are one pixel
// thick, or up to two if M is up to three quarters of a pixel off.
CESTER_TEST(aPointTowardsTheDividedSideLeavesHoles, subdivision,
    for (int p = 0; p < POINTS; p++) {
        for (int side = 0; side < 2; side++) {
            const Stats *small = &s_small[p][side ? RIGHT : LEFT][TOWARDS_DIVIDED];
            const Stats *large = &s_large[p][side ? RIGHT : LEFT][TOWARDS_DIVIDED];
            cester_assert_uint_eq(s_holed[p][side][0], small->holed);
            cester_assert_uint_eq(s_holed[p][side][1], small->holes);
            cester_assert_uint_eq(s_holed[p][side][2], small->thickest);
            cester_assert_uint_ge(large->holed, 1);
            cester_assert_uint_eq(s_holed[p][side][2], large->thickest);
        }
    }
)

// With both sides divided at M the triangle A,M,B covers pixels of one of them.
CESTER_TEST(fillerIsVisible, subdivision,
    for (int p = 0; p < POINTS; p++) {
        cester_assert_uint_ge(s_small[p][BOTH_FILLED][1].fillerSeen + s_small[p][BOTH_FILLED][2].fillerSeen, 100);
        cester_assert_uint_eq(0, s_small[p][BOTH_FILLED][ON_THE_EDGE].fillerSeen);
    }
)
