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

// What GP1(01h) and GP1(00h) do to a command that has all its words and is being
// drawn, how fast DMA2 walks through empty linked list nodes, and which rows a
// rectangle drawn inside the vblank gets in 480-line interlaced mode.
//
// The reset commands cut the drawing short: the pixels up to that point stay, the
// rest never comes, and GPUSTAT.26 is back within 200 cycles. The next command can
// follow at once. An empty node takes 10.24 cycles whether the GPU draws or not.
// GPUSTAT.31 is constant throughout the vblank, so the skipped rows are too.

#include <stdint.h>

#include "common/hardware/counters.h"
#include "common/hardware/dma.h"
#include "common/hardware/gpu.h"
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
#define T2V HW_U32(0xbf801120)
#define T2M HW_U32(0xbf801124)
#define XY(x, y) (((uint32_t)(y) << 16) | (uint32_t)(x))
#define IDLE 0x04000000u
#define NODES 4096

enum { FILL, RECT, SEMI, TRI, GTRI, QUAD, COPY, VLINE, SHAPES };
static const char * const s_names[] = {"fill", "rect", "semirect", "tri", "gtri", "quad", "copy", "vline"};
static const uint16_t s_w[] = {640, 256, 128, 320, 320, 256, 256, 2};
static const uint16_t s_h[] = {480, 240, 240, 240, 240, 240, 96, 480};

static uint16_t s_ref[480];
static uint16_t s_got[480];
static uint32_t s_list[NODES] __attribute__((aligned(16)));
static int s_crit;
static uint32_t s_dpcr;

static void waitIdle(void) {
    uint32_t n = 0;
    while (((GPU_STATUS & 0x14000000) != 0x14000000) && (n < 1000000)) n++;
    if (n >= 1000000) P("TIMEOUT idle %08x\n", GPU_STATUS);
}

static void spin(uint32_t cycles) {
    while (cycles > 30000) {
        uint32_t t = T2V;
        while (((T2V - t) & 0xffff) < 30000);
        cycles -= 30000;
    }
    uint32_t t = T2V;
    while (((T2V - t) & 0xffff) < cycles);
}

static void env(void) {
    GPU_DATA = 0xe1000420;
    GPU_DATA = 0xe3000000;
    GPU_DATA = 0xe4000000 | 1023 | (511 << 10);
    GPU_DATA = 0xe5000000;
    GPU_DATA = 0xe6000000;
}

static void base(void) {
    DMA_CTRL[2].CHCR = 0;
    GPU_STATUS = 0;
    env();
    waitIdle();
}

static void fill(uint32_t color, unsigned x, unsigned y, unsigned w, unsigned h) {
    GPU_DATA = 0x02000000 | color;
    GPU_DATA = XY(x, y);
    GPU_DATA = XY(w, h);
}

// All of these start at 0,0. Returns the time of the last word.
static uint32_t draw(int shape) {
    unsigned w = s_w[shape];
    unsigned h = s_h[shape];
    switch (shape) {
        case FILL: fill(0xffffff, 0, 0, w, h); break;
        case RECT: GPU_DATA = 0x60ffffff; GPU_DATA = 0; GPU_DATA = XY(w, h); break;
        case SEMI: GPU_DATA = 0x62ffffff; GPU_DATA = 0; GPU_DATA = XY(w, h); break;
        case TRI: GPU_DATA = 0x20ffffff; GPU_DATA = 0; GPU_DATA = XY(w, 0); GPU_DATA = XY(0, h); break;
        case GTRI:
            GPU_DATA = 0x30ffffff; GPU_DATA = 0; GPU_DATA = 0xffffff; GPU_DATA = XY(w, 0);
            GPU_DATA = 0xffffff; GPU_DATA = XY(0, h); break;
        case QUAD:
            GPU_DATA = 0x28ffffff; GPU_DATA = 0; GPU_DATA = XY(w, 0); GPU_DATA = XY(0, h);
            GPU_DATA = XY(w, h); break;
        case COPY: GPU_DATA = 0x80000000; GPU_DATA = XY(640, 0); GPU_DATA = 0; GPU_DATA = XY(w, h); break;
        case VLINE: GPU_DATA = 0x40ffffff; GPU_DATA = 0; GPU_DATA = XY(0, h - 1); break;
    }
    return T2V;
}

// Counts the drawn pixels of each row.
static void readback(uint16_t *rows, unsigned w, unsigned h) {
    waitIdle();
    GPU_DATA = 0xc0000000;
    GPU_DATA = 0;
    GPU_DATA = XY(w, h);
    while (!(GPU_STATUS & 0x08000000));
    for (unsigned y = 0; y < h; y++) {
        unsigned c = 0;
        for (unsigned x = 0; x < w; x += 2) {
            uint32_t d = GPU_DATA;
            if (d & 0x7fff) c++;
            if (d & 0x7fff0000) c++;
        }
        rows[y] = c;
    }
}

static void prepare(int shape) {
    base();
    // A height of 512 would be 0.
    fill(0, 0, 0, 1008, 511);
    fill(0, 1008, 0, 16, 511);
    if (shape == COPY) fill(0xffffff, 640, 0, 256, 96);
    waitIdle();
}

static uint32_t until(uint32_t from) {
    uint32_t n = 0;
    while (!(GPU_STATUS & IDLE) && (n < 1000000)) n++;
    return (T2V - from) & 0xffff;
}

static uint32_t s_total, s_pixels;
static uint32_t s_rows, s_after, s_drawn, s_t26;

static uint32_t sum(const uint16_t *rows, unsigned from, unsigned to) {
    uint32_t n = 0;
    for (unsigned y = from; y < to; y++) n += rows[y];
    return n;
}

// Complete rows from the top, and the pixels below the first incomplete one.
static void compare(int shape) {
    unsigned h = s_h[shape];
    s_rows = 0;
    readback(s_got, s_w[shape], h);
    while ((s_rows < h) && (s_got[s_rows] == s_ref[s_rows])) s_rows++;
    s_after = sum(s_got, s_rows + 1, h);
    s_drawn = sum(s_got, 0, h);
}

static void reference(int shape) {
    prepare(shape);
    readback(s_ref, s_w[shape], s_h[shape]);
    cester_assert_uint_eq(0, sum(s_ref, 0, s_h[shape]));
    s_total = until(draw(shape));
    readback(s_ref, s_w[shape], s_h[shape]);
    s_pixels = sum(s_ref, 0, s_h[shape]);
    P("%s: %d pixels in %d cycles\n", s_names[shape], s_pixels, s_total);
}

// How many words of the 16x8 fill at 992,496 are there.
static unsigned small(void) {
    waitIdle();
    GPU_DATA = 0xc0000000;
    GPU_DATA = XY(992, 496);
    GPU_DATA = XY(16, 8);
    while (!(GPU_STATUS & 0x08000000));
    unsigned c = 0;
    for (int i = 0; i < 64; i++) c += GPU_DATA == 0x7fff7fff;
    return c;
}

// Optionally sends the next command right behind the reset.
static void abortAt(int shape, uint32_t command, uint32_t delay, int next) {
    prepare(shape);
    uint32_t t0 = draw(shape);
    while (((T2V - t0) & 0xffff) < delay);
    uint32_t t1 = T2V;
    GPU_STATUS = command;
    if (next) fill(0xffffff, 992, 496, 16, 8);
    s_t26 = until(t1);
    // Long enough for the whole shape, had it gone on.
    spin(70000);
    if (!command) env();
    compare(shape);
    P("%s GP1(%02xh) at %d: idle after %d, %d rows, %d pixels, %d below\n", s_names[shape], command >> 24,
      (t1 - t0) & 0xffff, s_t26, s_rows, s_drawn, s_after);
    if (!next) return;
    unsigned c = small();
    if (c != 64) {
        // Lost, or only read wrong?
        spin(5000);
        GPU_STATUS = 0x01000000;
        P("next command missing: %d of 64 words, then %d\n", c, small());
    }
    cester_assert_uint_eq(64, c);
}

// A fill, eight small rectangles and an end, sent by DMA2. Stops the DMA first, or not.
// No fills for the small ones: on a v2 GPU about one in a hundred comes out without its first row, right behind
// another fill.
static unsigned list(int interlaced, uint32_t command, uint32_t delay, int stop) {
    prepare(FILL);
    if (interlaced) {
        GPU_STATUS = 0x08000027;
        GPU_STATUS = 0x03000000;
    }
    uint32_t *p = s_list;
    for (int i = 0; i < 9; i++, p += 4) {
        p[0] = 0x03000000 | ((uint32_t)(p + 4) & 0xffffff);
        p[1] = i ? 0x60ffffff : 0x02ffffff;
        p[2] = i ? XY(640 + 16 * i, 0) : 0;
        p[3] = i ? XY(16, 8) : XY(640, 480);
    }
    p[0] = 0x00ffffff;
    GPU_STATUS = 0x04000002;
    DMA_CTRL[2].MADR = (uint32_t)s_list & 0xffffff;
    DMA_CTRL[2].BCR = 0;
    DMA_CTRL[2].CHCR = 0x01000401;
    uint32_t t0 = T2V;
    while (((T2V - t0) & 0xffff) < delay);
    if (stop) {
        DMA_CTRL[2].CHCR = 0x401;
        GPU_STATUS = 0x04000000;
        GPU_STATUS = 0x02000000;
    }
    uint32_t t1 = T2V;
    GPU_STATUS = command;
    s_t26 = until(t1);
    spin(70000);
    uint32_t chcr = DMA_CTRL[2].CHCR;
    if (!command) env();
    compare(FILL);
    GPU_DATA = 0xc0000000;
    GPU_DATA = XY(656, 0);
    GPU_DATA = XY(128, 1);
    while (!(GPU_STATUS & 0x08000000));
    unsigned c = 0;
    for (int i = 0; i < 64; i++) c += GPU_DATA == 0x7fff7fff;
    P("list %s%s GP1(%02xh) at %d: idle after %d, %d rows, %d of 64 words of the rectangles\n",
      interlaced ? "480i" : "240p", stop ? "" : " left running", command >> 24, (t1 - t0) & 0xffff, s_t26, s_rows, c);
    cester_assert_uint_eq(0, chcr & 0x01000000);
    return c;
}

// Empty nodes one word apart, going down the way DMA6 writes them.
static __attribute__((noinline)) void walk(int drawing, unsigned nodes) {
    uint32_t list = (uint32_t)s_list & 0xffffff;
    for (unsigned i = 1; i < nodes; i++) s_list[i] = list + (i - 1) * 4;
    s_list[0] = 0xffffff;
    uint32_t best = 0xffffffff;
    uint32_t busy = 0;
    for (int r = 0; r < 6; r++) {
        base();
        GPU_STATUS = 0x04000002;
        DMA_CTRL[2].MADR = list + (nodes - 1) * 4;
        DMA_CTRL[2].BCR = 0;
        if (drawing) { draw(FILL); spin(400); }
        uint32_t t0 = T2V;
        DMA_CTRL[2].CHCR = 0x01000401;
        uint32_t n = 0;
        while ((DMA_CTRL[2].CHCR & 0x01000000) && (n < 100000)) n++;
        uint32_t t = (T2V - t0) & 0xffff;
        busy += !(GPU_STATUS & IDLE);
        if (r && (t < best)) best = t;
    }
    P("%d empty nodes, GPU %s: %d cycles\n", nodes, drawing ? "drawing" : "idle", best);
    cester_assert_uint_eq(drawing ? 6 : 0, busy);
    cester_assert_uint_ge(best, nodes * 10);
    cester_assert_uint_le(best, nodes * 21 / 2 + 20);
}

static uint16_t s_vbl;
static unsigned s_seen;

static void vblank(void) {
    IREG = ~1u;
    while (!(IREG & 1));
    s_vbl = COUNTERS[1].value;
}
static uint16_t line(void) { return COUNTERS[1].value - s_vbl; }

// A 16x32 rectangle, a number of lines after the start of the vblank.
static void vblankRows(unsigned y, unsigned at, int skip) {
    waitIdle();
    GPU_DATA = 0xe1000400;
    fill(0, 0, 0, 16, 32);
    GPU_DATA = 0xe1000000;
    waitIdle();
    if (skip) vblank();
    vblank();
    while (line() < at);
    uint32_t s1 = GPU_STATUS;
    GPU_DATA = 0x60ffffff;
    GPU_DATA = 0;
    GPU_DATA = XY(16, 32);
    waitIdle();
    uint32_t s2 = GPU_STATUS;
    unsigned end = line();
    while (line() < 100);
    unsigned display = GPU_STATUS >> 31;
    readback(s_got, 16, 32);
    uint32_t mask = 0;
    for (int i = 0; i < 32; i++) if (s_got[i]) mask |= 1u << i;
    P("Y=%d, lines %d to %d of the vblank: GPUSTAT.31=%d, %d in the display, rows %08x\n", y, at, end, s1 >> 31,
      display, mask);
    s_seen |= 1u << display;
    cester_assert_uint_eq(y, s1 >> 31);
    cester_assert_uint_eq(y, s2 >> 31);
    cester_assert_uint_le(end, 20);
    cester_assert_uint_eq(y ? 0x55555555 : 0xaaaaaaaa, mask);
}

)

CESTER_BEFORE_ALL(gpu_abort_drawing,
    s_crit = enterCriticalSection();
    s_dpcr = DPCR;
    DPCR |= 0x00000800;
    IMASK = 0;
    T2M = 0;
    GPU_STATUS = 0;
    GPU_STATUS = 0x10000007;
    P("GPU %s\n", (GPU_DATA & 0xffffff) == 2 ? "v2" : "v0");
)

CESTER_AFTER_ALL(gpu_abort_drawing,
    GPU_STATUS = 0;
    DPCR = s_dpcr;
    if (s_crit) leaveCriticalSection();
)

CESTER_TEST(abortWhileDrawing, gpu_abort_drawing,
    for (int shape = 0; shape < SHAPES; shape++) {
        reference(shape);
        uint32_t total = s_total;
        // GP1(02h) doesn't stop anything.
        abortAt(shape, 0x02000000, total / 2, 0);
        cester_assert_uint_eq(s_pixels, s_drawn);
        for (int c = 0; c < 2; c++) {
            for (int next = 0; next < 2; next++) {
                abortAt(shape, c << 24, 0, next);
                cester_assert_uint_lt(s_drawn, s_pixels / 20);
                for (int i = 1; i < 4; i++) {
                    abortAt(shape, c << 24, total * i / 4, next);
                    uint32_t expected = s_pixels * i / 4;
                    cester_assert_uint_ge(s_drawn, expected - s_pixels / 20);
                    cester_assert_uint_le(s_drawn, expected + s_pixels / 20);
                    // The quad's second half and the line's columns don't go row by row.
                    if ((shape != QUAD) && (shape != VLINE)) cester_assert_uint_eq(0, s_after);
                    if (!next) cester_assert_uint_lt(s_t26, 400);
                }
            }
        }
    }
)

CESTER_TEST(abortedList, gpu_abort_drawing,
    reference(FILL);
    for (int i = 0; i < 2; i++) {
        for (int c = 0; c < 2; c++) {
            cester_assert_uint_eq(0, list(i, c << 24, 1100, 1));
            cester_assert_uint_lt(s_rows, 30);
            cester_assert_uint_eq(0, list(i, c << 24, 10000, 1));
            cester_assert_uint_lt(s_rows, 240);
            cester_assert_uint_eq(64, list(i, c << 24, 40000, 1));
            cester_assert_uint_eq(480, s_rows);
        }
        // With the DMA left running, the fill is cut short, the first rectangle was
        // in the FIFO and is lost, and the others come.
        cester_assert_uint_eq(56, list(i, 0x01000000, 1100, 0));
        cester_assert_uint_lt(s_rows, 30);
        cester_assert_uint_eq(56, list(i, 0x01000000, 10000, 0));
        cester_assert_uint_lt(s_rows, 240);
    }
)

CESTER_TEST(emptyNodes, gpu_abort_drawing,
    for (int drawing = 0; drawing < 2; drawing++) {
        walk(drawing, 64);
        walk(drawing, 512);
        walk(drawing, 2048);
    }
    walk(0, 4096);
)

CESTER_TEST(rowsInVblank, gpu_abort_drawing,
    base();
    GPU_STATUS = 0x06c60260;
    GPU_STATUS = 0x07000000 | 0x010 | (0x100 << 10);
    GPU_STATUS = 0x08000027;
    GPU_STATUS = 0x03000000;
    COUNTERS[1].mode = 0x0100;
    for (unsigned y = 0; y < 2; y++) {
        GPU_STATUS = 0x05000000 | (y << 10);
        for (int i = 0; i < 4; i++) vblank();
        s_seen = 0;
        for (int i = 0; i < 4; i++) vblankRows(y, 3, i & 1);
        // Both fields came by.
        cester_assert_uint_eq(3, s_seen);
        for (int i = 0; i < 4; i++) vblankRows(y, 15, i & 1);
    }
)
