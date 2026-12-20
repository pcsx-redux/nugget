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
 * GPU draw and transfer time per primitive class, against size.
 *
 * Each sample writes one command to GP0 from the CPU (or sends it through DMA
 * channel 2) and counts root counter 2 cycles (system clock) until GPUSTAT
 * bits 26 and 28 both read 1. The counter is unwrapped on every poll, so a
 * sample can run past 65536 cycles. Every sample is paired with a baseline:
 * the same number of GP0(00h) words through the same loop. Five pairs per
 * point; the line prints min, median and max of the raw time and the median
 * baseline, in CPU cycles.
 *
 * The display is on, 320x240 15-bit NTSC, showing the area being drawn.
 * Arm D repeats some classes with the display disabled (GP1(03h)).
 *
 * Output lines, one per point:
 *   P arm quad gouraud tex semi dither x w h min med max base list cold
 *     tex: 0 untextured, 4/8/15 texture depth. semi: 0 opaque, 1..4 is
 *     GP0(E1h) blend mode 0..3. list: median per primitive of a DMA linked
 *     list of 16 copies (sizes up to 64 only, else 0). cold: median with
 *     GP0(01h) before each sample (textured, arm M only, else 0).
 *   R arm size tex semi raw w h min med max base cold (size 0 variable,
 *     1/8/16 the fixed-size commands)
 *   L arm kind dither semi segs len min med max base
 *   F w h min med max base                            GP0(02h)
 *   C w h min med max base                            GP0(80h)
 *   U mode w h min med max base                       GP0(A0h), mode 0 CPU, 1 DMA2
 *   D mode w h min med max base                       GP0(C0h), mode 0 CPU, 1 DMA2
 *   B bs w h min med max ok                           GP0(A0h) by DMA2, block size bs
 *   Q kind gouraud tex semi win cold raw mask w h min med max base
 *                                                     eight-shape arm, see shapeClass()
 *   S tex u v w h first second_min second_med second_max third base
 *                                                     second draw after GP0(01h), see repeatPoint()
 *   V tex semi win cold fixed w h min med max base    rectangle widths, see widthPoint()
 *   Y sx sy dx dy w h min med max base                GP0(80h) by position and shape
 *   O w h ox oy row: runs | good runs                 overlapping GP0(80h), see overlapCase()
 *   N tex semi mode win w h min med max base          textured quads not mapped 1:1, see mappedArm()
 *   Z2 kind area min med max base                     partly clipped primitives, see clipArm()
 *   I b10 kind h f0 f1 time base                      480i with GP0(E1h) bit 10, see interlaceArm()
 *   L2 side kind n min med max base bad               clip sweep off the left/right, see leftClipArm()
 *   L3 orient end order g n min med max base          clipped lines, see lineClipArm()
 *   A2 kind cx min med max base                       drawing-area window moved, see areaSweepArm()
 *   L4 slope dir exit order n min med max base        line tails by exit edge, see lineTailArm()
 * Arm T repeats the textured classes inside a 16x16 texture window.
 * Arm Z draws primitives that cover no pixel (clipped or degenerate), see
 * zeroArm().
 * Every class also prints "K <tag> drawn=<0|1> grow=<0|1>": drawn reads one
 * pixel back after a draw over a cleared background, grow says the largest
 * size took longer than the smallest by the class's margin.
 *
 * Lines come from buildLineCommand() in prims.c.
 */

#include <stdint.h>

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "common/hardware/hwregs.h"
#include "common/syscalls/syscalls.h"
#include "prim.h"
#include "prims.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
#define R32(a) (*(volatile uint32_t *)(a))
#define D2_MADR R32(0xbf8010a0)
#define D2_BCR R32(0xbf8010a4)
#define D2_CHCR R32(0xbf8010a8)
#define D_DPCR R32(0xbf8010f0)
#define D_DICR R32(0xbf8010f4)
#define T2_VALUE R32(0xbf801120)
#define T2_MODE R32(0xbf801124)
#define GPU_READ R32(0xbf801810)

#define REPS 5
#define LIST_COPIES 16
#define LIST_MAX_SIZE 64
#define CMD_MAX 64
#define BIG_WORDS (240 * 240 / 2)
#define SENTINEL_FILL 0x080808u
#define SENTINEL_PIXEL 0x0421u
#define UPLOAD_Y 256
#define COPY_DST_X 256
#define COPY_DST_Y 256

static uint32_t s_cmd[CMD_MAX];
static const uint32_t s_zero[CMD_MAX];
static uint32_t s_list[LIST_COPIES * (CMD_MAX + 1)];
static uint32_t s_big[BIG_WORDS];
static int s_interruptsWereEnabled;

static uint32_t s_acc, s_prev;

static unsigned s_classes, s_badDraw, s_badGrow, s_badZero;
static unsigned s_lineClasses, s_lineBadDraw, s_lineBadGrow, s_lineUnbuilt;
static uint32_t s_idx7, s_idx7Primed;

static inline void tick(void) {
    uint32_t t = T2_VALUE & 0xffff;
    s_acc += (t - s_prev) & 0xffff;
    s_prev = t;
}

static inline void startClock(void) {
    s_prev = T2_VALUE & 0xffff;
    s_acc = 0;
}

static inline int gpuIdle(void) { return (GPU_STATUS & 0x14000000) == 0x14000000; }

static void waitIdle(void) {
    while (!gpuIdle()) {
    }
}

static inline void waitIdleTimed(void) {
    while (!gpuIdle()) tick();
    tick();
}

// A command longer than the 16-word GP0 FIFO (gouraud polylines past 7
// segments) written unpaced never completes on SCPH-1000 or SCPH-1001.
// timeWordsLong writes the first 16 words unpaced, as every shorter command is
// written, then waits for GPUSTAT bit 25 (FIFO not full, with GP1(04h)=1)
// before each later word. Polling while the GPU draws costs the command almost
// nothing: a 19-word polyline, which also completes unpaced, times the same
// either way. So the GP0(00h) baseline stays unpaced, as the CPU cost of
// writing n words. Commands of 16 words or fewer never reach this path.
#define GP0_FIFO_WORDS 16

static uint32_t timeWordsLong(const uint32_t *w, unsigned n) {
    waitIdle();
    startClock();
    for (unsigned i = 0; i < n; i++) {
        if (i >= GP0_FIFO_WORDS) {
            while (!(GPU_STATUS & 0x02000000)) tick();
        }
        GPU_DATA = w[i];
        if ((i & 15) == 15) tick();
    }
    waitIdleTimed();
    return s_acc;
}

static uint32_t timeWords(const uint32_t *w, unsigned n, int pace) {
    if (n > GP0_FIFO_WORDS && w != s_zero) return timeWordsLong(w, n);
    waitIdle();
    startClock();
    for (unsigned i = 0; i < n; i++) {
        if (pace && (i & 7) == 0) {
            while (!(GPU_STATUS & 0x02000000)) tick();
        }
        GPU_DATA = w[i];
        if ((i & 15) == 15) tick();
    }
    waitIdleTimed();
    return s_acc;
}

static uint32_t timeList(const uint32_t *w, unsigned n) {
    for (unsigned k = 0; k < LIST_COPIES; k++) {
        uint32_t *node = &s_list[k * (n + 1)];
        uint32_t next = k + 1 < LIST_COPIES ? ((uint32_t)&s_list[(k + 1) * (n + 1)] & 0xffffff) : 0xffffff;
        node[0] = (n << 24) | next;
        for (unsigned i = 0; i < n; i++) node[i + 1] = w[i];
    }
    waitIdle();
    GPU_STATUS = 0x04000002;
    startClock();
    D2_MADR = (uint32_t)&s_list[0] & 0xffffff;
    D2_BCR = 0;
    D2_CHCR = 0x01000401;
    while (D2_CHCR & 0x01000000) tick();
    GPU_STATUS = 0x04000001;
    waitIdleTimed();
    return s_acc;
}

static void sort5(uint32_t *v) {
    for (int i = 1; i < REPS; i++) {
        uint32_t x = v[i];
        int j = i - 1;
        while (j >= 0 && v[j] > x) {
            v[j + 1] = v[j];
            j--;
        }
        v[j + 1] = x;
    }
}

struct Sample {
    uint32_t min, med, max, base;
};

static struct Sample measure(const uint32_t *w, unsigned n, int pace) {
    uint32_t t[REPS], b[REPS];
    for (int r = 0; r < REPS; r++) {
        t[r] = timeWords(w, n, pace);
        b[r] = timeWords(s_zero, n, pace);
    }
    sort5(t);
    sort5(b);
    struct Sample s = {t[0], t[REPS / 2], t[REPS - 1], b[REPS / 2]};
    return s;
}

// Median with the texture cache invalidated (GP0(01h)) before every sample.
static uint32_t measureCold(const uint32_t *w, unsigned n) {
    uint32_t t[REPS];
    for (int r = 0; r < REPS; r++) {
        waitIdle();
        GPU_DATA = 0x01000000;
        waitIdle();
        t[r] = timeWords(w, n, 0);
    }
    sort5(t);
    return t[REPS / 2];
}

static uint32_t measureList(const uint32_t *w, unsigned n) {
    uint32_t t[REPS];
    for (int r = 0; r < REPS; r++) t[r] = timeList(w, n);
    sort5(t);
    return t[REPS / 2] / LIST_COPIES;
}

static uint32_t net(const struct Sample *s) { return s->med > s->base ? s->med - s->base : 0; }

static void gp0Fill(unsigned x, unsigned y, unsigned w, unsigned h, uint32_t color) {
    waitIdle();
    GPU_DATA = 0x02000000 | color;
    GPU_DATA = (y << 16) | x;
    GPU_DATA = (h << 16) | w;
    waitIdle();
}

// A readback whose GPUSTAT.27 never rises returns a word that is not VRAM data, and
// s_readTimeouts counts it so everyClassDraws fails instead of grading on that word.
static unsigned s_readTimeouts;
static uint32_t readWord(unsigned x, unsigned y) {
    waitIdle();
    GPU_DATA = 0xc0000000;
    GPU_DATA = (y << 16) | x;
    GPU_DATA = (1 << 16) | 2;
    unsigned polls = 0;
    while (!(GPU_STATUS & 0x08000000) && polls < 400000) polls++;
    if (polls == 400000) {
        // Clear the half-taken C0h so the next waitIdle() cannot wait on it.
        s_readTimeouts++;
        GPU_STATUS = 0x01000000;
        return 0xffffffff;
    }
    uint32_t v = GPU_READ;
    waitIdle();
    return v;
}

static uint16_t readPixel(unsigned x, unsigned y) { return readWord(x, y) & 0xffff; }

static void uploadRect(unsigned x, unsigned y, unsigned w, unsigned h, uint16_t (*gen)(unsigned, unsigned)) {
    waitIdle();
    GPU_DATA = 0xa0000000;
    GPU_DATA = (y << 16) | x;
    GPU_DATA = (h << 16) | w;
    unsigned i = 0;
    for (unsigned yy = 0; yy < h; yy++) {
        for (unsigned xx = 0; xx < w; xx += 2, i++) {
            if ((i & 7) == 0) {
                while (!(GPU_STATUS & 0x02000000)) {
                }
            }
            GPU_DATA = (uint32_t)gen(xx, yy) | ((uint32_t)gen(xx + 1, yy) << 16);
        }
    }
    waitIdle();
}

static uint16_t genTexel15(unsigned x, unsigned y) {
    uint16_t v = (uint16_t)((x * 0x0843u + y * 0x1085u + 0x0421u) & 0x7fff);
    if (!v) v = 1;
    return v | 0x8000;
}

static uint16_t genIndex(unsigned x, unsigned y) { return (uint16_t)(x * 0x3197u + y * 0x5ac3u); }

static uint16_t genClut(unsigned x, unsigned y) {
    (void)y;
    uint16_t v = (uint16_t)((x * 0x0c63u + 0x0842u) & 0x7fff);
    if (!v) v = 1;
    return v | 0x8000;
}

static void setupGpu(void) {
    GPU_STATUS = 0x00000000;
    GPU_STATUS = 0x06000000 | 0x260 | (0xc60 << 12);
    GPU_STATUS = 0x07000000 | 0x010 | (0x100 << 10);
    GPU_STATUS = 0x05000000;
    GPU_STATUS = 0x08000001;
    GPU_DATA = 0xe1000400;
    GPU_DATA = 0xe2000000;
    GPU_DATA = 0xe3000000;
    GPU_DATA = 0xe4000000 | 1023 | (511 << 10);
    GPU_DATA = 0xe5000000;
    GPU_DATA = 0xe6000000;
    GPU_STATUS = 0x03000000;
    GPU_STATUS = 0x04000001;
    waitIdle();
    uploadRect(TP4_X, 0, 64, 256, genIndex);
    uploadRect(TP8_X, 0, 128, 256, genIndex);
    uploadRect(TP15_X, 0, 256, 256, genTexel15);
    uploadRect(512, CLUT4_Y, 16, 1, genClut);
    uploadRect(512, CLUT8_Y, 256, 1, genClut);
}

static void setE1(unsigned tex, unsigned semi, unsigned dither) {
    uint32_t v = (abr(semi) << 5) | (1u << 10) | (dither << 9);
    if (tex) v |= tpageX(tex) | (tdepth(tex) << 7);
    waitIdle();
    GPU_DATA = 0xe1000000 | v;
    waitIdle();
}

static void classDone(char kind, unsigned tag, int drawn, int grow, int isLine) {
    ramsyscall_printf("K %c %x drawn=%d grow=%d\n", kind, tag, drawn, grow);
    if (isLine) {
        s_lineClasses++;
        if (!drawn) s_lineBadDraw++;
        if (!grow) s_lineBadGrow++;
    } else {
        s_classes++;
        if (!drawn) s_badDraw++;
        if (!grow) s_badGrow++;
    }
}

static const unsigned s_polySizes[] = {1, 2, 4, 8, 16, 32, 64, 96, 128, 160, 192, 240};
#define N_POLY_SIZES (sizeof(s_polySizes) / sizeof(s_polySizes[0]))

static int polyDrawn(unsigned quad, unsigned g, unsigned tex, unsigned semi) {
    gp0Fill(0, 0, 256, 256, SENTINEL_FILL);
    unsigned n = buildPoly(s_cmd, quad, g, tex, semi, 0, 240, 240);
    timeWords(s_cmd, n, 0);
    waitIdle();
    return readPixel(60, 60) != SENTINEL_PIXEL;
}

static void polyPoint(char arm, unsigned quad, unsigned g, unsigned tex, unsigned semi, unsigned d, unsigned x0,
                      unsigned w, unsigned h, struct Sample *out) {
    unsigned n = buildPoly(s_cmd, quad, g, tex, semi, x0, w, h);
    struct Sample s = measure(s_cmd, n, 0);
    uint32_t list = (w <= LIST_MAX_SIZE && h <= LIST_MAX_SIZE && arm == 'M') ? measureList(s_cmd, n) : 0;
    uint32_t cold = (tex && arm == 'M') ? measureCold(s_cmd, n) : 0;
    ramsyscall_printf("P %c %d %d %d %d %d %d %d %d %d %d %d %d %d %d\n", arm, quad, g, tex, semi, d, x0, w, h, s.min,
                      s.med, s.max, s.base, list, cold);
    if (out) *out = s;
}

static void polyClass(char arm, unsigned quad, unsigned g, unsigned tex, unsigned semi, unsigned d) {
    setE1(tex, semi, d);
    struct Sample first = {0}, last = {0};
    for (unsigned i = 0; i < N_POLY_SIZES; i++) {
        unsigned L = s_polySizes[i];
        struct Sample s;
        polyPoint(arm, quad, g, tex, semi, d, 0, L, L, &s);
        if (i == 0) first = s;
        last = s;
    }
    int drawn = polyDrawn(quad, g, tex, semi);
    unsigned tag = (quad << 16) | (g << 12) | (tex << 4) | (semi << 1) | d;
    classDone(arm, tag, drawn, net(&last) > net(&first) + 1000, 0);
}

static void polyShapes(unsigned quad, unsigned g, unsigned tex, unsigned semi, unsigned d) {
    setE1(tex, semi, d);
    for (unsigned i = 0; i < N_POLY_SIZES; i++) {
        unsigned L = s_polySizes[i];
        polyPoint('W', quad, g, tex, semi, d, 0, L, 8, 0);
        polyPoint('H', quad, g, tex, semi, d, 0, 8, L, 0);
    }
    for (unsigned x0 = 0; x0 < 16; x0++) polyPoint('X', quad, g, tex, semi, d, x0, 64, 64, 0);
}

static const unsigned s_rectSizes[] = {1, 2, 4, 8, 16, 32, 64, 128, 240};
#define N_RECT_SIZES (sizeof(s_rectSizes) / sizeof(s_rectSizes[0]))

static void rectPoint(char arm, unsigned size, unsigned tex, unsigned semi, unsigned raw, unsigned w, unsigned h,
                      struct Sample *out) {
    unsigned n = buildRect(s_cmd, size, tex, semi, raw, w, h);
    struct Sample s = measure(s_cmd, n, 0);
    uint32_t cold = (tex && arm == 'M') ? measureCold(s_cmd, n) : 0;
    ramsyscall_printf("R %c %d %d %d %d %d %d %d %d %d %d %d\n", arm, size, tex, semi, raw, w, h, s.min, s.med, s.max,
                      s.base, cold);
    if (out) *out = s;
}

static void rectClass(char arm, unsigned tex, unsigned semi, unsigned raw) {
    setE1(tex, semi, 0);
    struct Sample first = {0}, last = {0};
    for (unsigned i = 0; i < N_RECT_SIZES; i++) {
        unsigned L = s_rectSizes[i];
        struct Sample s;
        rectPoint(arm, 0, tex, semi, raw, L, L, &s);
        if (i == 0) first = s;
        last = s;
    }
    rectPoint(arm, 1, tex, semi, raw, 1, 1, 0);
    rectPoint(arm, 8, tex, semi, raw, 8, 8, 0);
    rectPoint(arm, 16, tex, semi, raw, 16, 16, 0);
    gp0Fill(0, 0, 256, 256, SENTINEL_FILL);
    unsigned n = buildRect(s_cmd, 0, tex, semi, raw, 240, 240);
    timeWords(s_cmd, n, 0);
    int drawn = readPixel(60, 60) != SENTINEL_PIXEL;
    unsigned tag = 0x100000 | (tex << 4) | (semi << 1) | raw;
    classDone(arm, tag, drawn, net(&last) > net(&first) + 1000, 0);
}

static const unsigned s_lineLens[] = {1, 2, 4, 8, 16, 32, 64, 128, 255};
#define N_LINE_LENS (sizeof(s_lineLens) / sizeof(s_lineLens[0]))
static const unsigned s_lineSegs[] = {2, 4, 8, 16};

static void lineClass(unsigned kind, unsigned semi, unsigned d) {
    unsigned k = kind | (semi ? LINE_SEMI : 0);
    if (!buildLineCommand(s_cmd, k, 1, (kind & LINE_POLY) ? 2 : 1)) {
        s_lineUnbuilt++;
        ramsyscall_printf("L kind %d unbuilt\n", k);
        return;
    }
    setE1(0, semi, d);
    struct Sample first = {0}, last = {0};
    unsigned segs = (kind & LINE_POLY) ? 2 : 1;
    for (unsigned i = 0; i < N_LINE_LENS; i++) {
        unsigned n = buildLineCommand(s_cmd, k, s_lineLens[i], segs);
        struct Sample s = measure(s_cmd, n, 0);
        ramsyscall_printf("L M %d %d %d %d %d %d %d %d %d\n", k, d, semi, segs, s_lineLens[i], s.min, s.med, s.max,
                          s.base);
        if (i == 0) first = s;
        last = s;
    }
    if (kind & LINE_POLY) {
        for (unsigned i = 0; i < sizeof(s_lineSegs) / sizeof(s_lineSegs[0]); i++) {
            unsigned n = buildLineCommand(s_cmd, k, 64, s_lineSegs[i]);
            struct Sample s = measure(s_cmd, n, 0);
            ramsyscall_printf("L S %d %d %d %d %d %d %d %d %d\n", k, d, semi, s_lineSegs[i], 64, s.min, s.med, s.max,
                              s.base);
        }
    }
    gp0Fill(0, 0, 256, 256, SENTINEL_FILL);
    unsigned n = buildLineCommand(s_cmd, k, 255, segs);
    timeWords(s_cmd, n, 0);
    int drawn = readPixel(0, 0) != SENTINEL_PIXEL;
    classDone('L', 0x200000 | (k << 4) | (semi << 1) | d, drawn, net(&last) > net(&first) + 64, 1);
}

static const unsigned s_fillSizes[] = {16, 32, 48, 64, 128, 256};

static void fillClass(void) {
    struct Sample first = {0}, last = {0};
    for (unsigned i = 0; i < sizeof(s_fillSizes) / sizeof(s_fillSizes[0]); i++) {
        unsigned L = s_fillSizes[i];
        s_cmd[0] = 0x02000000 | 0x50a020;
        s_cmd[1] = 0;
        s_cmd[2] = (L << 16) | L;
        struct Sample s = measure(s_cmd, 3, 0);
        ramsyscall_printf("F %d %d %d %d %d %d\n", L, L, s.min, s.med, s.max, s.base);
        if (i == 0) first = s;
        last = s;
    }
    // Draw check on the measured packet itself (the largest size, colour 50a020h = 2a84h).
    gp0Fill(0, 0, 256, 256, SENTINEL_FILL);
    waitIdle();
    for (unsigned k = 0; k < 3; k++) GPU_DATA = s_cmd[k];
    waitIdle();
    unsigned L = s_fillSizes[sizeof(s_fillSizes) / sizeof(s_fillSizes[0]) - 1];
    classDone('F', 0x300000, readPixel(0, 0) == 0x2a84 && readPixel(L - 1, L - 1) == 0x2a84,
              net(&last) > net(&first) + 1000, 0);
}

static void copyClass(void) {
    struct Sample first = {0}, last = {0};
    gp0Fill(0, 0, 256, 256, 0x00f8f8);
    for (unsigned i = 0; i < N_RECT_SIZES; i++) {
        unsigned L = s_rectSizes[i];
        s_cmd[0] = 0x80000000;
        s_cmd[1] = 0;
        s_cmd[2] = vtx(COPY_DST_X, COPY_DST_Y);
        s_cmd[3] = (L << 16) | L;
        struct Sample s = measure(s_cmd, 4, 0);
        ramsyscall_printf("C %d %d %d %d %d %d\n", L, L, s.min, s.med, s.max, s.base);
        if (i == 0) first = s;
        last = s;
    }
    gp0Fill(COPY_DST_X, COPY_DST_Y, 256, 240, SENTINEL_FILL);
    s_cmd[3] = (240 << 16) | 240;
    timeWords(s_cmd, 4, 0);
    classDone('C', 0x400000, readPixel(COPY_DST_X + 60, COPY_DST_Y + 60) == 0x03ff,
              net(&last) > net(&first) + 1000, 0);
}

struct Shape {
    uint16_t w, h;
};
static const struct Shape s_xferShapes[] = {{8, 8}, {16, 16}, {32, 32}, {64, 64}, {128, 128}, {240, 240}, {320, 16}, {16, 240}};
#define N_XFER (sizeof(s_xferShapes) / sizeof(s_xferShapes[0]))

static unsigned s_dmaTimeouts;

// |dma| is the DMA2 block size in words, 0 for CPU writes.
static uint32_t timeUpload(unsigned w, unsigned h, unsigned dma) {
    unsigned words = w * h / 2;
    waitIdle();
    startClock();
    GPU_DATA = 0xa0000000;
    GPU_DATA = vtx(0, UPLOAD_Y);
    GPU_DATA = (h << 16) | w;
    if (dma) {
        GPU_STATUS = 0x04000002;
        D2_MADR = (uint32_t)s_big & 0xffffff;
        D2_BCR = dma | ((words / dma) << 16);
        D2_CHCR = 0x01000201;
        unsigned polls = 0;
        while (D2_CHCR & 0x01000000) {
            tick();
            if (++polls > 4000000) {
                D2_CHCR = 0x00000201;
                s_dmaTimeouts++;
                GPU_STATUS = 0x01000000;
                break;
            }
        }
        GPU_STATUS = 0x04000001;
    } else {
        for (unsigned i = 0; i < words; i++) {
            if ((i & 7) == 0) {
                while (!(GPU_STATUS & 0x02000000)) tick();
            }
            GPU_DATA = s_big[i];
            if ((i & 15) == 15) tick();
        }
    }
    waitIdleTimed();
    return s_acc;
}

static uint32_t timeDownload(unsigned w, unsigned h, int dma) {
    unsigned words = w * h / 2;
    waitIdle();
    startClock();
    GPU_DATA = 0xc0000000;
    GPU_DATA = 0;
    GPU_DATA = (h << 16) | w;
    while (!(GPU_STATUS & 0x08000000)) tick();
    if (dma) {
        GPU_STATUS = 0x04000003;
        D2_MADR = (uint32_t)s_big & 0xffffff;
        D2_BCR = 16 | ((words / 16) << 16);
        D2_CHCR = 0x01000200;
        while (D2_CHCR & 0x01000000) tick();
        GPU_STATUS = 0x04000001;
    } else {
        for (unsigned i = 0; i < words; i++) {
            while (!(GPU_STATUS & 0x08000000)) tick();
            s_big[i] = GPU_READ;
            if ((i & 15) == 15) tick();
        }
    }
    waitIdleTimed();
    return s_acc;
}

static void xferClass(char kind, int dma) {
    struct Sample first = {0}, last = {0};
    for (unsigned i = 0; i < N_XFER; i++) {
        unsigned w = s_xferShapes[i].w, h = s_xferShapes[i].h;
        uint32_t t[REPS], b[REPS];
        for (int r = 0; r < REPS; r++) {
            if (kind == 'U') {
                for (unsigned j = 0; j < w * h / 2; j++) s_big[j] = 0x7c1f03e0u ^ (j * 0x00210021u);
                t[r] = timeUpload(w, h, dma ? 16 : 0);
            } else {
                t[r] = timeDownload(w, h, dma);
            }
            b[r] = timeWords(s_zero, 3, 0);
        }
        sort5(t);
        sort5(b);
        struct Sample s = {t[0], t[REPS / 2], t[REPS - 1], b[REPS / 2]};
        ramsyscall_printf("%c %d %d %d %d %d %d %d\n", kind, dma, w, h, s.min, s.med, s.max, s.base);
        if (i == 0) first = s;
        if (w == 240) last = s;
    }
    int ok;
    if (kind == 'U') {
        ok = readPixel(0, UPLOAD_Y) == (s_big[0] & 0xffff);
    } else {
        gp0Fill(0, 0, 16, 16, 0x00f8f8);
        s_big[0] = 0;
        timeDownload(16, 16, dma);
        ok = (s_big[0] & 0xffff) == 0x03ff;
    }
    classDone(kind, 0x500000 | dma, ok, net(&last) > net(&first) + 1000, 0);
}

// A0h upload through DMA2 at other block sizes. Prints
//   B bs w h min med max ok   (ok: first and last pixel read back)
// Stops at 16 words: a 240x240 upload in 36-word blocks on an SCPH-1000, and
// in 60-word blocks on an SCPH-1001, stopped the CPU with the transfer still
// running (32 on the SCPH-1000 stopped it once in five).
static unsigned s_blockFails;
static void uploadBlockSizes(void) {
    unsigned timeoutsBefore = s_dmaTimeouts;
    static const uint8_t sizes[] = {1, 2, 4, 8, 16};
    static const struct Shape shapes[] = {{16, 16}, {64, 64}, {240, 240}, {320, 16}};
    for (unsigned b = 0; b < sizeof(sizes); b++) {
        for (unsigned i = 0; i < sizeof(shapes) / sizeof(shapes[0]); i++) {
            unsigned w = shapes[i].w, h = shapes[i].h, words = w * h / 2;
            uint32_t t[REPS];
            for (int r = 0; r < REPS; r++) {
                for (unsigned j = 0; j < words; j++) s_big[j] = 0x7c1f03e0u ^ ((j + r) * 0x00210021u);
                t[r] = timeUpload(w, h, sizes[b]);
            }
            int ok = readPixel(0, UPLOAD_Y) == (s_big[0] & 0xffff) &&
                     readPixel(w - 1, UPLOAD_Y + h - 1) == (s_big[words - 1] >> 16);
            if (!ok) s_blockFails++;
            sort5(t);
            ramsyscall_printf("B %d %d %d %d %d %d %d\n", sizes[b], w, h, t[0], t[REPS / 2], t[REPS - 1], ok);
        }
    }
    if (s_dmaTimeouts != timeoutsBefore) s_blockFails++;
    ramsyscall_printf("B timeouts=%d\n", s_dmaTimeouts);
}

// Textured classes again with a 16x16 texture window (GP0(E2h)), so the
// texels stay in the cache whatever the primitive size.
static void windowArm(void) {
    waitIdle();
    GPU_DATA = 0xe2000000 | 0x1e | (0x1e << 5);
    for (unsigned quad = 0; quad < 2; quad++)
        for (unsigned g = 0; g < 2; g++)
            for (unsigned ti = 1; ti < 4; ti++)
                for (unsigned semi = 0; semi < 5; semi += 4) polyClass('T', quad, g, ti == 1 ? 4 : ti == 2 ? 8 : 15, semi, 0);
    for (unsigned ti = 1; ti < 4; ti++) rectClass('T', ti == 1 ? 4 : ti == 2 ? 8 : 15, 0, 1);
    waitIdle();
    GPU_DATA = 0xe2000000;
}

// Primitives that draw no pixel, to time setup on its own. Prints
//   Z how quad gouraud tex semi L min med max base
// how 0: the primitive at (0,0)..(L,L) with the drawing area moved to
// (1000,500)..(1010,510), so it is clipped away entirely. how 1: every vertex
// at (0,0). how 2: vertices on one row, (0,0) (L,0) (0,0) [(L,0)], no area.
// Rects: how 0 clipped, how 3 width 0, how 4 height 0 (quad=2 in the line).
static void zeroPoint(unsigned how, unsigned quad, unsigned g, unsigned tex, unsigned semi, unsigned L) {
    unsigned n;
    if (quad == 2) {
        n = buildRect(s_cmd, 0, tex, semi, 0, how == 3 ? 0 : L, how == 4 ? 0 : L);
    } else {
        n = buildPoly(s_cmd, quad, g, tex, semi, 0, how == 1 ? 0 : L, how == 0 ? L : 0);
    }
    struct Sample s = measure(s_cmd, n, 0);
    ramsyscall_printf("Z %d %d %d %d %d %d %d %d %d %d\n", how, quad, g, tex, semi, L, s.min, s.med, s.max, s.base);
}

static void zeroArm(void) {
    static const unsigned sizes[] = {1, 64, 240};
    for (unsigned quad = 0; quad < 3; quad++)
        for (unsigned g = 0; g < (quad == 2 ? 1u : 2u); g++)
            for (unsigned ti = 0; ti < 4; ti++)
                for (unsigned semi = 0; semi < 2; semi++) {
                    unsigned tex = ti == 0 ? 0 : ti == 1 ? 4 : ti == 2 ? 8 : 15;
                    setE1(tex, semi, 0);
                    waitIdle();
                    GPU_DATA = 0xe3000000 | 1000 | (500 << 10);
                    GPU_DATA = 0xe4000000 | 1010 | (510 << 10);
                    for (unsigned i = 0; i < 3; i++) zeroPoint(0, quad, g, tex, semi, sizes[i]);
                    waitIdle();
                    GPU_DATA = 0xe3000000;
                    GPU_DATA = 0xe4000000 | 1023 | (511 << 10);
                    if (quad == 2) {
                        for (unsigned i = 0; i < 3; i++) zeroPoint(3, quad, g, tex, semi, sizes[i]);
                        for (unsigned i = 0; i < 3; i++) zeroPoint(4, quad, g, tex, semi, sizes[i]);
                    } else {
                        zeroPoint(1, quad, g, tex, semi, 1);
                        for (unsigned i = 0; i < 3; i++) zeroPoint(2, quad, g, tex, semi, sizes[i]);
                    }
                }
    // Did the zero-pixel draws really draw nothing? Each is drawn over the
    // cleared background and the pixel it would have touched is read back
    // (sentinel 0421 = untouched).
    setE1(0, 0, 0);
    gp0Fill(0, 0, 256, 256, SENTINEL_FILL);
    unsigned n = buildPoly(s_cmd, 1, 0, 0, 0, 0, 240, 0);
    timeWords(s_cmd, n, 0);
    uint16_t quadRow = readPixel(60, 0);
    gp0Fill(0, 0, 256, 256, SENTINEL_FILL);
    n = buildPoly(s_cmd, 0, 0, 0, 0, 0, 0, 0);
    timeWords(s_cmd, n, 0);
    uint16_t triPoint = readPixel(0, 0);
    gp0Fill(0, 0, 256, 256, SENTINEL_FILL);
    n = buildRect(s_cmd, 0, 0, 0, 0, 0, 240);
    timeWords(s_cmd, n, 0);
    uint16_t rectW0 = readPixel(0, 60);
    gp0Fill(0, 0, 256, 256, SENTINEL_FILL);
    n = buildRect(s_cmd, 0, 0, 0, 0, 240, 0);
    timeWords(s_cmd, n, 0);
    uint16_t rectH0 = readPixel(60, 0);
    // and with the drawing area moved away, a full-size quad and rect
    waitIdle();
    GPU_DATA = 0xe3000000 | 1000 | (500 << 10);
    GPU_DATA = 0xe4000000 | 1010 | (510 << 10);
    gp0Fill(0, 0, 256, 256, SENTINEL_FILL);
    n = buildPoly(s_cmd, 1, 0, 0, 0, 0, 240, 240);
    timeWords(s_cmd, n, 0);
    n = buildRect(s_cmd, 0, 0, 0, 0, 240, 240);
    timeWords(s_cmd, n, 0);
    waitIdle();
    GPU_DATA = 0xe3000000;
    GPU_DATA = 0xe4000000 | 1023 | (511 << 10);
    uint16_t clipped = readPixel(60, 60);
    if (quadRow != SENTINEL_PIXEL || triPoint != SENTINEL_PIXEL || rectW0 != SENTINEL_PIXEL ||
        rectH0 != SENTINEL_PIXEL || clipped != SENTINEL_PIXEL)
        s_badZero++;
    ramsyscall_printf("Z control quadrow=%04x tripoint=%04x rectw0=%04x recth0=%04x clipped=%04x\n", quadRow, triPoint,
                      rectW0, rectH0, clipped);
}

// Shape arm: one class drawn in eight shapes, five at 3840 pixels and three at
// about 15k, so the fit separates the per-row cost from the per-pixel cost.
// Prints
//   Q kind gouraud tex semi win cold raw mask w h min med max base
// kind 0 triangle, 1 quad, 2 rectangle. win: inside a 16x16 texture window.
// cold: GP0(01h) before every sample. raw: rectangle with raw texture (0 =
// modulated). mask: GP0(E6h) value. min/med/max are over five medians of five
// samples, base is the median GP0(00h) baseline.
static const struct Shape s_shapes[] = {{240, 16}, {120, 32}, {64, 60}, {32, 120},
                                        {16, 240}, {240, 64}, {120, 128}, {64, 240}};
#define N_SHAPES (sizeof(s_shapes) / sizeof(s_shapes[0]))

static void setWindow(unsigned win) {
    waitIdle();
    GPU_DATA = win ? (0xe2000000 | 0x1e | (0x1e << 5)) : 0xe2000000;
    waitIdle();
}

static void setMask(unsigned mask) {
    waitIdle();
    GPU_DATA = 0xe6000000 | mask;
    waitIdle();
}

static unsigned buildShape(unsigned kind, unsigned g, unsigned tex, unsigned semi, unsigned raw, unsigned w,
                           unsigned h) {
    if (kind == 2) return buildRect(s_cmd, 0, tex, semi, raw, w, h);
    return buildPoly(s_cmd, kind, g, tex, semi, 0, w, h);
}

// clear: refill the drawing area before every sample, so a GP0(E6h) mask
// check never meets mask bits left by the previous draw (textured draws copy
// the texel's bit 15 into VRAM).
static void clearArea(unsigned clear) {
    if (clear) gp0Fill(0, 0, 256, 256, SENTINEL_FILL);
}

static struct Sample shapePoint(unsigned n, unsigned cold, unsigned clear) {
    clearArea(clear);
    timeWords(s_cmd, n, 0);
    uint32_t c[REPS], b[REPS];
    for (int k = 0; k < REPS; k++) {
        uint32_t t[REPS];
        for (int r = 0; r < REPS; r++) {
            clearArea(clear);
            if (cold) {
                waitIdle();
                GPU_DATA = 0x01000000;
                waitIdle();
            }
            t[r] = timeWords(s_cmd, n, 0);
        }
        sort5(t);
        c[k] = t[REPS / 2];
        b[k] = timeWords(s_zero, n, 0);
    }
    sort5(c);
    sort5(b);
    struct Sample s = {c[0], c[REPS / 2], c[REPS - 1], b[REPS / 2]};
    return s;
}

static void shapeClass(unsigned kind, unsigned g, unsigned tex, unsigned semi, unsigned win, unsigned cold,
                       unsigned raw, unsigned mask) {
    gp0Fill(0, 0, 256, 256, SENTINEL_FILL);
    setE1(tex, semi, 0);
    setWindow(win);
    setMask(mask);
    struct Sample first = {0}, big = {0};
    for (unsigned i = 0; i < N_SHAPES; i++) {
        unsigned w = s_shapes[i].w, h = s_shapes[i].h;
        unsigned n = buildShape(kind, g, tex, semi, raw, w, h);
        struct Sample s = shapePoint(n, cold, mask & 2);
        ramsyscall_printf("Q %d %d %d %d %d %d %d %d %d %d %d %d %d %d\n", kind, g, tex, semi, win, cold, raw, mask, w,
                          h, s.min, s.med, s.max, s.base);
        if (i == 0) first = s;
        if (i == 5) big = s;
    }
    gp0Fill(0, 0, 256, 256, SENTINEL_FILL);
    unsigned n = buildShape(kind, g, tex, semi, raw, 64, 240);
    timeWords(s_cmd, n, 0);
    int drawn = readPixel(10, 10) != SENTINEL_PIXEL;
    setMask(0);
    setWindow(0);
    unsigned tag = 0x600000 | (kind << 16) | (g << 15) | (tex << 8) | (semi << 5) | (win << 4) | (cold << 3) |
                   (raw << 2) | mask;
    classDone('Q', tag, drawn, net(&big) > net(&first) + 1000, 0);
}

// The same flat rectangle with GP0(E6h)=2 over pixels that all have the mask
// bit set, so nothing is drawn. Same Q format, mask printed as 6.
static void maskedShapes(void) {
    setE1(0, 0, 0);
    setMask(1);
    unsigned n = buildRect(s_cmd, 0, 0, 0, 0, 256, 256);
    timeWords(s_cmd, n, 0);
    setMask(2);
    for (unsigned i = 0; i < N_SHAPES; i++) {
        unsigned w = s_shapes[i].w, h = s_shapes[i].h;
        n = buildRect(s_cmd, 0, 0, 0, 0, w, h);
        struct Sample s = shapePoint(n, 0, 0);
        ramsyscall_printf("Q 2 0 0 0 0 0 0 6 %d %d %d %d %d %d\n", w, h, s.min, s.med, s.max, s.base);
    }
    uint16_t before = readPixel(10, 10);
    s_cmd[0] = 0x60000000 | 0x2050a0;
    timeWords(s_cmd, n, 0);
    uint16_t after = readPixel(10, 10);
    setMask(0);
    gp0Fill(0, 0, 256, 256, SENTINEL_FILL);
    ramsyscall_printf("Q masked control before=%04x after=%04x\n", before, after);
    if (before != after || !(before & 0x8000)) s_badZero++;
}

// Second draw of the same opaque raw-textured rectangle after GP0(01h), no
// texture window. Prints
//   S tex u v w h first second_min second_med second_max third base
// first, third and base are medians, second is min/median/max over five.
static void repeatPoint(unsigned tex, unsigned u, unsigned v, unsigned w, unsigned h) {
    setE1(tex, 0, 0);
    unsigned n = buildRect(s_cmd, 0, tex, 0, 1, w, h);
    s_cmd[2] = (s_cmd[2] & 0xffff0000) | uvw(u, v);
    uint32_t a[REPS], b[REPS], c[REPS], z[REPS];
    for (int r = 0; r < REPS; r++) {
        waitIdle();
        GPU_DATA = 0x01000000;
        waitIdle();
        a[r] = timeWords(s_cmd, n, 0);
        b[r] = timeWords(s_cmd, n, 0);
        c[r] = timeWords(s_cmd, n, 0);
        z[r] = timeWords(s_zero, n, 0);
    }
    sort5(a);
    sort5(b);
    sort5(c);
    sort5(z);
    ramsyscall_printf("S %d %d %d %d %d %d %d %d %d %d %d\n", tex, u, v, w, h, a[REPS / 2], b[0], b[REPS / 2],
                      b[REPS - 1], c[REPS / 2], z[REPS / 2]);
}

static void repeatArm(void) {
    static const uint8_t s4[][4] = {{0, 0, 16, 16},  {0, 0, 32, 32},  {0, 0, 64, 64},  {16, 16, 64, 64},
                                    {0, 0, 96, 64},  {0, 0, 128, 64}, {0, 0, 64, 128}, {0, 0, 128, 128},
                                    {0, 0, 240, 64}, {0, 0, 128, 32}, {0, 0, 64, 96},  {0, 0, 32, 128}};
    static const uint8_t s8[][4] = {{0, 0, 16, 16},  {0, 0, 32, 32},  {0, 0, 32, 64},  {8, 16, 32, 64},
                                    {0, 0, 48, 64},  {0, 0, 64, 64},  {0, 0, 32, 128}, {0, 0, 64, 128},
                                    {0, 0, 64, 32},  {16, 8, 64, 32}, {0, 0, 64, 16},  {0, 0, 128, 16},
                                    {0, 0, 96, 32},  {0, 0, 128, 32}, {0, 0, 16, 64},  {0, 0, 32, 48}};
    static const uint8_t s15[][4] = {{0, 0, 16, 16}, {0, 0, 32, 32}, {8, 8, 32, 32}, {0, 0, 48, 32},
                                     {0, 0, 64, 32}, {0, 0, 32, 64}, {0, 0, 64, 64}, {0, 0, 32, 48},
                                     {0, 0, 64, 16}, {0, 0, 16, 64}};
    setWindow(0);
    for (unsigned i = 0; i < sizeof(s4) / sizeof(s4[0]); i++) repeatPoint(4, s4[i][0], s4[i][1], s4[i][2], s4[i][3]);
    for (unsigned i = 0; i < sizeof(s8) / sizeof(s8[0]); i++) repeatPoint(8, s8[i][0], s8[i][1], s8[i][2], s8[i][3]);
    for (unsigned i = 0; i < sizeof(s15) / sizeof(s15[0]); i++)
        repeatPoint(15, s15[i][0], s15[i][1], s15[i][2], s15[i][3]);
}

// Rectangles 16 rows high in narrow widths, to see the per-row cost by width.
// Prints
//   V tex semi win cold fixed w h min med max base
// fixed: drawn with the fixed-size 16x16 command (GP0(7Ch-7Fh) or 78h-7Bh)
// instead of the variable-size one.
static void widthPoint(unsigned tex, unsigned semi, unsigned win, unsigned cold, unsigned fixed, unsigned w,
                       unsigned h) {
    unsigned n = buildRect(s_cmd, fixed ? 16 : 0, tex, semi, tex ? 1 : 0, w, h);
    struct Sample s = shapePoint(n, cold, 0);
    ramsyscall_printf("V %d %d %d %d %d %d %d %d %d %d %d\n", tex, semi, win, cold, fixed, w, h, s.min, s.med, s.max,
                      s.base);
}

static void widthClass(unsigned tex, unsigned semi, unsigned win, unsigned cold) {
    static const uint8_t widths[] = {8, 14, 15, 16, 17, 24, 30, 31, 32, 33, 48, 63, 64, 65};
    setE1(tex, semi, 0);
    setWindow(win);
    for (unsigned i = 0; i < sizeof(widths); i++) widthPoint(tex, semi, win, cold, 0, widths[i], 16);
    widthPoint(tex, semi, win, cold, 0, 16, 64);
    widthPoint(tex, semi, win, cold, 1, 16, 16);
    setWindow(0);
}

// GP0(80h) copies. Prints
//   Y sx sy dx dy w h min med max base
static struct Sample copyPoint(unsigned sx, unsigned sy, unsigned dx, unsigned dy, unsigned w, unsigned h) {
    s_cmd[0] = 0x80000000;
    s_cmd[1] = vtx(sx, sy);
    s_cmd[2] = vtx(dx, dy);
    s_cmd[3] = (h << 16) | w;
    struct Sample s = measure(s_cmd, 4, 0);
    ramsyscall_printf("Y %d %d %d %d %d %d %d %d %d %d\n", sx, sy, dx, dy, w, h, s.min, s.med, s.max, s.base);
    return s;
}

static void copyArm(void) {
    setMask(0);
    // Shapes at 4096 pixels, and the eight-shape set, to another part of VRAM.
    static const struct Shape same[] = {{256, 16}, {128, 32}, {64, 64}, {32, 128}, {16, 256}};
    for (unsigned i = 0; i < sizeof(same) / sizeof(same[0]); i++) copyPoint(0, 0, 0, 256, same[i].w, same[i].h);
    for (unsigned i = 0; i < N_SHAPES; i++) copyPoint(0, 0, 0, 256, s_shapes[i].w, s_shapes[i].h);
    // Widths around the 128-pixel page, at two heights.
    static const uint16_t widths[] = {16,  32,  64,  96,  120, 124, 126, 127, 128, 129, 130, 136, 160, 192,
                                      248, 252, 254, 255, 256, 257, 258, 320, 384, 385, 512};
    for (unsigned hh = 8; hh <= 32; hh += 24)
        for (unsigned i = 0; i < sizeof(widths) / sizeof(widths[0]); i++) copyPoint(0, 0, 0, 256, widths[i], hh);
    // Destination and source alignment against a 128-column page.
    static const uint8_t dxs[] = {0, 1, 32, 64, 96, 127, 128};
    for (unsigned i = 0; i < sizeof(dxs); i++) copyPoint(0, 0, dxs[i], 256, 128, 16);
    for (unsigned i = 0; i < sizeof(dxs); i++) copyPoint(0, 0, dxs[i], 256, 64, 16);
    for (unsigned i = 0; i < sizeof(dxs); i++) copyPoint(dxs[i], 0, 0, 256, 128, 16);
    // Same rows against other rows: x=1 onto x=0, x=0 onto x=1, onto
    // itself, far along the same rows, one row down and up, other rows.
    static const struct Shape ip[] = {{318, 1}, {318, 2}, {318, 8}, {318, 32}, {160, 8}, {64, 8}, {64, 32}};
    for (unsigned i = 0; i < sizeof(ip) / sizeof(ip[0]); i++) {
        unsigned w = ip[i].w, h = ip[i].h;
        copyPoint(1, 300, 0, 300, w, h);
        copyPoint(0, 300, 1, 300, w, h);
        copyPoint(0, 300, 0, 300, w, h);
        copyPoint(1, 300, 400, 300, w, h);
        copyPoint(0, 300, 0, 301, w, h);
        copyPoint(0, 301, 0, 300, w, h);
        copyPoint(1, 300, 0, 364, w, h);
    }
}

// Overlapping GP0(80h) copies: which source pixel ends up where. A pattern
// whose value names its own position is uploaded at (0,384), a w x h block
// is copied from (64,392) by (ox,oy), and the destination is read back. Prints
//   O w h ox oy row: count@sx-dx,sy-dy ... | good=N runs=M
// (at most 40 runs printed) where good counts destination pixels holding the source pixel a copy
// through a buffer of the whole rectangle would put there.
static unsigned s_badOverlapControl;

static uint16_t genPos(unsigned x, unsigned y) { return (uint16_t)(0x8000 | ((y & 31) << 10) | (x & 1023)); }

static int readRect(unsigned x, unsigned y, unsigned w, unsigned h, uint32_t *out) {
    waitIdle();
    GPU_DATA = 0xc0000000;
    GPU_DATA = vtx(x, y);
    GPU_DATA = (h << 16) | w;
    unsigned words = (w * h + 1) / 2;
    for (unsigned i = 0; i < words; i++) {
        unsigned polls = 0;
        while (!(GPU_STATUS & 0x08000000) && polls < 400000) polls++;
        if (polls == 400000) {
            s_readTimeouts++;
            GPU_STATUS = 0x01000000;
            return 0;
        }
        out[i] = GPU_READ;
    }
    waitIdle();
    return 1;
}

static unsigned overlapCase(unsigned W, unsigned H, int ox, int oy) {
    const unsigned SX = 64, SY = 392;
    uploadRect(0, 384, 640, 32, genPos);
    unsigned dx = SX + ox, dy = SY + oy;
    s_cmd[0] = 0x80000000;
    s_cmd[1] = vtx(SX, SY);
    s_cmd[2] = vtx(dx, dy);
    s_cmd[3] = (H << 16) | W;
    timeWords(s_cmd, 4, 0);
    if (!readRect(dx, dy, W, H, s_big)) {
        ramsyscall_printf("O %d %d %d %d unread\n", W, H, ox, oy);
        return 0;
    }
    unsigned goodAll = 0;
    for (unsigned row = 0; row < H; row++) {
        unsigned good = 0, runs = 0, count = 0;
        int lastX = 0, lastY = 0;
        ramsyscall_printf("O %d %d %d %d %d:", W, H, ox, oy, row);
        for (unsigned col = 0; col < W; col++) {
            unsigned i = row * W + col;
            uint16_t v = (s_big[i / 2] >> ((i & 1) * 16)) & 0xffff;
            int sx = (int)(v & 1023), sy = 384 + (int)((v >> 10) & 31);
            int relX = sx - (int)(dx + col), relY = sy - (int)(dy + row);
            if (relX == -ox && relY == -oy && (v & 0x8000)) good++;
            if (col && relX == lastX && relY == lastY) {
                count++;
            } else {
                if (col) {
                    if (runs < 40) ramsyscall_printf(" %d@%d,%d", count, lastX, lastY);
                    runs++;
                }
                lastX = relX;
                lastY = relY;
                count = 1;
            }
        }
        if (runs < 40) ramsyscall_printf(" %d@%d,%d", count, lastX, lastY);
        runs++;
        ramsyscall_printf(" | good=%d runs=%d\n", good, runs);
        goodAll += good;
    }
    return goodAll;
}

static void overlapArm(void) {
    static const int8_t cases[][2] = {{-1, 0}, {1, 0},  {-2, 0}, {2, 0}, {-8, 0}, {8, 0},  {-16, 0},
                                      {16, 0}, {-32, 0}, {32, 0}, {0, 1}, {0, -1}, {1, 1}, {-1, -1},
                                      {0, 0}};
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) overlapCase(256, 4, cases[i][0], cases[i][1]);
    // Wider and taller blocks: row order when copying down or up, and the
    // 128-pixel chunks along a row.
    static const int16_t more[][4] = {{512, 16, 0, 1},  {512, 16, 0, -1}, {512, 16, 1, 1},  {512, 16, -1, 1},
                                      {512, 16, 1, -1}, {512, 2, 1, 0},   {384, 2, 64, 0},  {384, 2, 127, 0},
                                      {384, 2, 128, 0}, {384, 2, 129, 0}, {127, 2, 1, 0},   {128, 2, 1, 0},
                                      {129, 2, 1, 0},   {64, 2, 1, 0},    {130, 2, 2, 0},   {512, 2, -64, 0}};
    for (unsigned i = 0; i < sizeof(more) / sizeof(more[0]); i++)
        overlapCase(more[i][0], more[i][1], more[i][2], more[i][3]);
    // Controls: copies that do not overlap their source must land exactly.
    unsigned up = overlapCase(256, 4, 0, -8), down = overlapCase(256, 4, 0, 8);
    ramsyscall_printf("O control up=%d down=%d of %d\n", up, down, 256 * 4);
    if (up != 256 * 4 || down != 256 * 4) s_badOverlapControl++;
}

static void gapArms(void) {
    // Controls: rows already in the tables.
    shapeClass(2, 0, 15, 1, 0, 1, 1, 0);
    shapeClass(2, 0, 4, 0, 0, 1, 1, 0);
    shapeClass(1, 0, 0, 0, 0, 0, 0, 0);
    // Semi-transparent textured rectangles, cached and uncached.
    shapeClass(2, 0, 4, 1, 1, 0, 1, 0);
    shapeClass(2, 0, 4, 4, 1, 0, 1, 0);
    shapeClass(2, 0, 15, 1, 1, 0, 1, 0);
    shapeClass(2, 0, 4, 1, 0, 1, 1, 0);
    shapeClass(2, 0, 4, 4, 0, 1, 1, 0);
    shapeClass(2, 0, 8, 1, 0, 1, 1, 0);
    // Modulated (not raw) textured rectangles.
    shapeClass(2, 0, 15, 0, 0, 1, 0, 0);
    shapeClass(2, 0, 15, 0, 1, 0, 0, 0);
    shapeClass(2, 0, 15, 1, 1, 0, 0, 0);
    // Polygons not in the tables: 4/8bpp uncached semi, textured gouraud semi
    // and uncached.
    for (unsigned kind = 0; kind < 2; kind++) {
        shapeClass(kind, 0, 4, 1, 0, 1, 0, 0);
        shapeClass(kind, 0, 8, 1, 0, 1, 0, 0);
        shapeClass(kind, 1, 15, 1, 1, 0, 0, 0);
        shapeClass(kind, 1, 15, 0, 0, 1, 0, 0);
        shapeClass(kind, 1, 4, 0, 0, 1, 0, 0);
    }
    // GP0(E6h) on drawing.
    shapeClass(2, 0, 0, 0, 0, 0, 0, 1);
    shapeClass(2, 0, 0, 0, 0, 0, 0, 2);
    shapeClass(2, 0, 0, 1, 0, 0, 0, 2);
    shapeClass(2, 0, 15, 0, 0, 1, 1, 2);
    shapeClass(1, 0, 0, 0, 0, 0, 0, 2);
    shapeClass(1, 1, 15, 0, 1, 0, 0, 2);
    maskedShapes();
    // Rectangle widths, and the 16x16 tile.
    widthClass(0, 0, 0, 0);
    widthClass(0, 1, 0, 0);
    widthClass(4, 0, 1, 0);
    widthClass(4, 1, 1, 0);
    widthClass(15, 1, 0, 1);
    repeatArm();
    copyArm();
    overlapArm();
}

// Textured quads mapped other than 1:1. mode 0 1:1, 1 shrunk 2:1 (two texels
// per pixel each way), 2 enlarged 1:2, 3 rotated 45 degrees at scale 1. Each
// size is timed cold (GP0(01h) before every sample) and inside a 16x16 texture
// window (every texel cached, same pixels). Prints
//   N tex semi mode win w h min med max base
static unsigned buildMapped(unsigned tex, unsigned semi, unsigned mode, unsigned w, unsigned h) {
    unsigned n = 0;
    uint32_t tpage = tpageX(tex) | (abr(semi) << 5) | (tdepth(tex) << 7);
    s_cmd[n++] = ((0x2cu | (semi ? 2u : 0u)) << 24) | 0x808080;
    for (unsigned k = 0; k < 4; k++) {
        int x = (k & 1) ? (int)w : 0, y = (k & 2) ? (int)h : 0, u, v;
        if (mode == 1) {
            u = 2 * x, v = 2 * y;
        } else if (mode == 2) {
            u = x / 2, v = y / 2;
        } else if (mode == 3) {
            int dx = x - (int)w / 2, dy = y - (int)h / 2;
            u = 128 + (dx - dy) * 181 / 256, v = 128 + (dx + dy) * 181 / 256;
        } else {
            u = x, v = y;
        }
        uint32_t hi = k == 0 ? clutWord(tex) : k == 1 ? tpage : 0;
        s_cmd[n++] = vtx(x, y);
        s_cmd[n++] = uvw(u, v) | (hi << 16);
    }
    return n;
}

static void mappedArm(void) {
    static const uint8_t sizes[4][4] = {{32, 64, 96, 128}, {32, 64, 96, 112}, {32, 64, 96, 128}, {32, 64, 96, 128}};
    for (unsigned ti = 0; ti < 3; ti++) {
        unsigned tex = ti == 0 ? 4 : ti == 1 ? 8 : 15;
        for (unsigned semi = 0; semi < 2; semi++) {
            setE1(tex, semi, 0);
            for (unsigned mode = 0; mode < 4; mode++)
                for (unsigned win = 0; win < 2; win++) {
                    setWindow(win);
                    for (unsigned i = 0; i < 4; i++) {
                        unsigned w = sizes[mode][i];
                        unsigned n = buildMapped(tex, semi, mode, w, w);
                        struct Sample s = shapePoint(n, !win, 0);
                        ramsyscall_printf("N %d %d %d %d %d %d %d %d %d %d\n", tex, semi, mode, win, w, w, s.min, s.med,
                                          s.max, s.base);
                    }
                }
            setWindow(0);
        }
    }
}

// GP0(80h) heights at widths 128..512, to separate setup from the per-row page
// cost. Same Y lines as copyArm.
static void copyHeightArm(void) {
    static const uint8_t hs[] = {1, 2, 4, 8, 16, 32, 64, 128};
    for (unsigned w = 128; w <= 512; w += 128)
        for (unsigned i = 0; i < sizeof(hs); i++) copyPoint(0, 0, 0, 256, w, hs[i]);
}

// 640x480 interlaced, drawing with GP0(E1h) bit 10 set and clear. Every
// sample is printed with GPUSTAT bit 31 read before and after it:
//   I b10 kind h f0 f1 time base
// kind 0 flat rectangle, 1 flat semi, 2 raw 15bpp uncached. 240 wide, at (0,0).
static void interlaceArm(void) {
    GPU_STATUS = 0x08000027;
    GPU_STATUS = 0x07000000 | 0x010 | (0x100 << 10);
    static const uint8_t hs[] = {16, 64, 128, 240};
    for (unsigned b10 = 0; b10 < 2; b10++)
        for (unsigned kind = 0; kind < 3; kind++)
            for (unsigned i = 0; i < sizeof(hs); i++) {
                unsigned tex = kind == 2 ? 15 : 0, semi = kind == 1;
                uint32_t e1 = (abr(semi) << 5) | (b10 << 10);
                if (tex) e1 |= tpageX(tex) | (tdepth(tex) << 7);
                waitIdle();
                GPU_DATA = 0xe1000000 | e1;
                unsigned n = buildRect(s_cmd, 0, tex, semi, tex ? 1 : 0, 240, hs[i]);
                for (int r = 0; r < 10; r++) {
                    if (tex) {
                        waitIdle();
                        GPU_DATA = 0x01000000;
                        waitIdle();
                    }
                    waitIdle();
                    uint32_t f0 = GPU_STATUS >> 31;
                    uint32_t t = timeWords(s_cmd, n, 0);
                    uint32_t f1 = GPU_STATUS >> 31;
                    uint32_t b = timeWords(s_zero, n, 0);
                    ramsyscall_printf("I %d %d %d %d %d %d %d\n", b10, kind, hs[i], f0, f1, t, b);
                }
            }
    // Which lines a bit-10-clear draw skips: 4 rows read back, with the field.
    // The background is filled with bit 10 set, because GP0(02h) skips the
    // same rows as a draw when it is clear (see tests/gpu/dfe-480i).
    waitIdle();
    GPU_DATA = 0xe1000400;
    gp0Fill(0, 0, 256, 256, SENTINEL_FILL);
    waitIdle();
    GPU_DATA = 0xe1000000;
    unsigned n = buildRect(s_cmd, 0, 0, 0, 0, 16, 4);
    waitIdle();
    uint32_t f = GPU_STATUS >> 31;
    timeWords(s_cmd, n, 0);
    ramsyscall_printf("I control field=%d rows=%04x %04x %04x %04x\n", f, readPixel(8, 0), readPixel(8, 1),
                      readPixel(8, 2), readPixel(8, 3));
    GPU_STATUS = 0x08000001;
    setE1(0, 0, 0);
}

// Partly clipped primitives: the drawing area is cut so half of the
// primitive is outside it, on each side. Prints
//   Z2 kind area min med max base
// kind 0 flat rect 128x128 at (64,64), 1 raw 15bpp uncached rect there, 2 flat
// triangle (64,64) (192,64) (64,192), 3 the same with its vertices in reverse
// order, 4 15bpp uncached semi triangle there, 5 flat triangle (192,64)
// (192,192) (64,192). area 0 whole VRAM, 1 x>=128, 2 x<=127, 3 y>=128,
// 4 y<=127, 5 none of it (1000,500)-(1010,510).
static unsigned buildClipped(unsigned kind) {
    unsigned n = 0;
    if (kind < 2) {
        n = buildRect(s_cmd, 0, kind ? 15 : 0, 0, kind, 128, 128);
        s_cmd[1] = vtx(64, 64);
        return n;
    }
    static const uint16_t tv[4][3][2] = {{{64, 64}, {192, 64}, {64, 192}},
                                         {{64, 192}, {192, 64}, {64, 64}},
                                         {{64, 64}, {192, 64}, {64, 192}},
                                         {{192, 64}, {192, 192}, {64, 192}}};
    unsigned t = kind == 2 ? 0 : kind == 3 ? 1 : kind == 4 ? 2 : 3;
    unsigned tex = kind == 4;
    uint32_t tpage = tpageX(15) | (tdepth(15) << 7);
    s_cmd[n++] = ((tex ? 0x26u : 0x20u) << 24) | (tex ? 0x808080 : s_colors[0]);
    for (unsigned k = 0; k < 3; k++) {
        s_cmd[n++] = vtx(tv[t][k][0], tv[t][k][1]);
        if (tex) s_cmd[n++] = uvw(tv[t][k][0] - 64, tv[t][k][1] - 64) | ((k == 1 ? tpage : 0) << 16);
    }
    return n;
}

static void clipArm(void) {
    static const uint16_t areas[6][4] = {{0, 0, 1023, 511},   {128, 0, 1023, 511}, {0, 0, 127, 511},
                                         {0, 128, 1023, 511}, {0, 0, 1023, 127},   {1000, 500, 1010, 510}};
    for (unsigned kind = 0; kind < 6; kind++) {
        setE1(kind == 1 || kind == 4 ? 15 : 0, kind == 4, 0);
        for (unsigned a = 0; a < 6; a++) {
            waitIdle();
            GPU_DATA = 0xe3000000 | areas[a][0] | (areas[a][1] << 10);
            GPU_DATA = 0xe4000000 | areas[a][2] | (areas[a][3] << 10);
            unsigned n = buildClipped(kind);
            struct Sample s = shapePoint(n, kind == 1 || kind == 4, 0);
            ramsyscall_printf("Z2 %d %d %d %d %d %d\n", kind, a, s.min, s.med, s.max, s.base);
            if (kind == 0 && a == 1) {
                gp0Fill(0, 0, 256, 256, SENTINEL_FILL);
                timeWords(s_cmd, n, 0);
                ramsyscall_printf("Z2 control left=%04x right=%04x\n", readPixel(100, 100), readPixel(150, 100));
            }
        }
    }
    waitIdle();
    GPU_DATA = 0xe3000000;
    GPU_DATA = 0xe4000000 | 1023 | (511 << 10);
    setE1(0, 0, 0);
}

// Left-clip sweep: a primitive 128 rows high whose visible part is always 32
// pixels wide, extended n pixels past the left edge of the drawing area (or,
// side 1, past the right edge). Prints
//   L2 side kind n min med max base bad
// kind 0 flat rect, 1 raw 15bpp uncached rect, 2 gouraud quad, 3 15bpp
// uncached quad with u stepping 1/4 per pixel. bad: visible pixels that differ
// from the same primitive drawn with the drawing area not cutting it, plus
// 10000 for each pixel of that reference left at the background.
static unsigned buildLeftClip(unsigned kind, unsigned x0, unsigned n) {
    const unsigned y0 = 256, h = 128, w = 32 + n;
    unsigned c = 0;
    if (kind < 2) {
        c = buildRect(s_cmd, 0, kind ? 15 : 0, 0, kind, w, h);
        s_cmd[1] = vtx(x0, y0);
        return c;
    }
    uint32_t tpage = tpageX(15) | (tdepth(15) << 7);
    s_cmd[c++] = ((kind == 2 ? 0x38u : 0x2cu) << 24) | (kind == 2 ? s_colors[0] : 0x808080);
    for (unsigned k = 0; k < 4; k++) {
        unsigned x = x0 + ((k & 1) ? w : 0), y = y0 + ((k & 2) ? h : 0);
        if (kind == 2 && k) s_cmd[c++] = s_colors[k];
        s_cmd[c++] = vtx(x, y);
        if (kind == 3) s_cmd[c++] = uvw(((k & 1) ? w : 0) / 4, (k & 2) ? h : 0) | ((k == 1 ? tpage : 0) << 16);
    }
    return c;
}

static unsigned visibleDiff(unsigned kind, unsigned x0, unsigned n, unsigned ax) {
    unsigned c = buildLeftClip(kind, x0, n);
    static uint32_t ref[32 * 128 / 2];
    waitIdle();
    GPU_DATA = 0xe3000000 | (256 << 10);
    GPU_DATA = 0xe4000000 | 1023 | (511 << 10);
    gp0Fill(ax, 256, 32, 128, SENTINEL_FILL);
    timeWords(s_cmd, c, 0);
    if (!readRect(ax, 256, 32, 128, ref)) return 9999;
    waitIdle();
    GPU_DATA = 0xe3000000 | ax | (256 << 10);
    GPU_DATA = 0xe4000000 | (ax + 31) | (383 << 10);
    gp0Fill(ax, 256, 32, 128, SENTINEL_FILL);
    timeWords(s_cmd, c, 0);
    if (!readRect(ax, 256, 32, 128, s_big)) return 9999;
    unsigned bad = 0;
    for (unsigned i = 0; i < 32 * 128 / 2; i++) {
        uint32_t d = ref[i] ^ s_big[i];
        bad += (d & 0xffff) != 0;
        bad += (d >> 16) != 0;
        // A reference pixel still at the background means the unclipped draw
        // did not cover the window, so the comparison proves nothing.
        if ((ref[i] & 0xffff) == SENTINEL_PIXEL || (ref[i] >> 16) == SENTINEL_PIXEL) bad += 10000;
    }
    return bad;
}

static void leftClipArm(void) {
    static const uint16_t ns[] = {0, 1, 2, 3, 4, 5, 8, 9, 16, 17, 64, 65, 256, 512, 768};
    for (unsigned side = 0; side < 2; side++)
        for (unsigned kind = 0; kind < 4; kind++) {
            unsigned tex = kind == 1 || kind == 3;
            setE1(tex ? 15 : 0, 0, 0);
            for (unsigned i = 0; i < sizeof(ns) / sizeof(ns[0]); i++) {
                unsigned n = ns[i];
                // side 0: area x 800..831, primitive from 800-n. side 1: area
                // x 160..191, primitive from 160.
                unsigned ax = side ? 160 : 800, x0 = side ? 160 : 800 - n;
                unsigned bad = visibleDiff(kind, x0, n, ax);
                unsigned c = buildLeftClip(kind, x0, n);
                struct Sample s = shapePoint(c, tex, 0);
                ramsyscall_printf("L2 %d %d %d %d %d %d %d %d\n", side, kind, n, s.min, s.med, s.max, s.base, bad);
            }
        }
    waitIdle();
    GPU_DATA = 0xe3000000;
    GPU_DATA = 0xe4000000 | 1023 | (511 << 10);
    setE1(0, 0, 0);
}

// Lines clipped by the drawing area. 64 pixels visible along the major axis,
// extended n pixels past the clipping edge. Prints
//   L3 orient end order g n min med max base
// orient 0 horizontal, 1 vertical, 2 45 degrees, 3 x-major 2:1, 4 y-major 1:2,
// 5 horizontal poly-line of two collinear segments (GP0(48h)/58h). end 0: the
// clipped part is at the first vertex, 1: at the second. order 1 swaps the two
// vertices (the poly-line keeps its middle vertex). g: gouraud.
static unsigned buildClipLine(unsigned orient, unsigned end, unsigned order, unsigned g, unsigned n, unsigned *area) {
    int ymaj = orient == 1 || orient == 4;
    int len = 64 + n;
    int minor = orient == 2 ? len : orient >= 3 && orient <= 4 ? len / 2 : 0;
    // start of the major axis and the clipping window on it
    int a0 = end ? (ymaj ? 64 : 160) : (ymaj ? 320 : 800);
    int major0 = end ? a0 : a0 - (int)n, major1 = major0 + len - 1;
    int m0 = ymaj ? 16 : 16;
    int x0, y0, x1, y1;
    if (ymaj) {
        y0 = major0, y1 = major1, x0 = m0, x1 = m0 + minor;
        area[0] = 0, area[1] = a0, area[2] = 1023, area[3] = a0 + 63;
    } else {
        x0 = major0, x1 = major1, y0 = orient == 0 || orient == 5 ? 300 : m0, y1 = y0 + minor;
        area[0] = a0, area[1] = 0, area[2] = a0 + 63, area[3] = 511;
    }
    if (order) {
        int t = x0;
        x0 = x1, x1 = t, t = y0, y0 = y1, y1 = t;
    }
    unsigned c = 0;
    uint32_t op = 0x40 | (g ? 0x10 : 0) | (orient == 5 ? 0x08 : 0);
    s_cmd[c++] = (op << 24) | s_colors[0];
    s_cmd[c++] = vtx(x0, y0);
    if (orient == 5) {
        if (g) s_cmd[c++] = s_colors[1];
        s_cmd[c++] = vtx((x0 + x1) / 2, y0);
    }
    if (g) s_cmd[c++] = s_colors[2];
    s_cmd[c++] = vtx(x1, y1);
    if (orient == 5) s_cmd[c++] = 0x55555555;
    return c;
}

static void setArea(const unsigned *a) {
    waitIdle();
    GPU_DATA = 0xe3000000 | a[0] | (a[1] << 10);
    GPU_DATA = 0xe4000000 | a[2] | (a[3] << 10);
}

static void lineClipArm(void) {
    static const uint16_t ns[] = {0, 1, 2, 3, 4, 8, 16, 64, 256, 512, 768};
    setE1(0, 0, 0);
    for (unsigned orient = 0; orient < 6; orient++)
        for (unsigned end = 0; end < 2; end++)
            for (unsigned order = 0; order < 2; order++)
                for (unsigned g = 0; g < 2; g++)
                    for (unsigned i = 0; i < sizeof(ns) / sizeof(ns[0]); i++) {
                        unsigned n = ns[i];
                        int ymaj = orient == 1 || orient == 4;
                        // keep every vertex inside 0..1023 / 0..511 and the
                        // line inside the GPU's 1023x511 limit
                        if (ymaj && n > 256) continue;
                        if (orient == 2 && n > 256) continue;
                        if (orient == 3 && n > 768) continue;
                        unsigned area[4];
                        unsigned c = buildClipLine(orient, end, order, g, n, area);
                        setArea(area);
                        struct Sample s = shapePoint(c, 0, 0);
                        ramsyscall_printf("L3 %d %d %d %d %d %d %d %d %d\n", orient, end, order, g, n, s.min, s.med,
                                          s.max, s.base);
                    }
    unsigned full[4] = {0, 0, 1023, 511};
    setArea(full);
}

// Fixed primitives, the drawing area's 32-pixel-wide window moved along them
// (GP0(E3h)/E4h), so the clipped count changes and the primitive does not.
// Prints
//   A2 kind cx min med max base
// kind 0 flat rect (0,256) 992x128, 1 raw 15bpp uncached rect there,
// 2 gouraud quad there, 3 15bpp uncached quad there (u = x/4), 4 flat
// triangle (0,256) (1023,256) (512,767), 5 gouraud triangle there, 6 15bpp
// uncached triangle there (u = x/4). Window x cx..cx+31, rows 256..383.
static unsigned buildFixed(unsigned kind) {
    unsigned c = 0;
    if (kind < 2) {
        c = buildRect(s_cmd, 0, kind ? 15 : 0, 0, kind, 992, 128);
        s_cmd[1] = vtx(0, 256);
        return c;
    }
    unsigned tri = kind >= 4, g = kind == 2 || kind == 5, tex = kind == 3 || kind == 6;
    static const uint16_t qv[4][2] = {{0, 256}, {992, 256}, {0, 384}, {992, 384}};
    static const uint16_t tv[3][2] = {{0, 256}, {1023, 256}, {512, 767}};
    unsigned nv = tri ? 3 : 4;
    uint32_t tpage = tpageX(15) | (tdepth(15) << 7);
    s_cmd[c++] = ((0x20u | (g ? 0x10 : 0) | (tri ? 0 : 0x08) | (tex ? 0x04 : 0)) << 24) |
                 (tex && !g ? 0x808080 : s_colors[0]);
    for (unsigned k = 0; k < nv; k++) {
        unsigned x = tri ? tv[k][0] : qv[k][0], y = tri ? tv[k][1] : qv[k][1];
        if (g && k) s_cmd[c++] = s_colors[k];
        s_cmd[c++] = vtx(x, y);
        if (tex) s_cmd[c++] = uvw(x / 4, y - 256) | ((k == 1 ? tpage : 0) << 16);
    }
    return c;
}

static void areaSweepArm(void) {
    static const uint16_t rq[] = {0, 1, 2, 3, 4, 8, 16, 64, 256, 512, 768, 960};
    static const uint16_t rt[] = {128, 129, 130, 131, 132, 136, 144, 192, 256, 384, 512, 640, 768, 832};
    for (unsigned kind = 0; kind < 7; kind++) {
        unsigned tex = kind == 1 || kind == 3 || kind == 6;
        setE1(tex ? 15 : 0, 0, 0);
        unsigned tri = kind >= 4;
        unsigned cnt = tri ? sizeof(rt) / sizeof(rt[0]) : sizeof(rq) / sizeof(rq[0]);
        for (unsigned i = 0; i < cnt; i++) {
            unsigned cx = tri ? rt[i] : rq[i];
            unsigned area[4] = {cx, 256, cx + 31, 383};
            setArea(area);
            unsigned c = buildFixed(kind);
            struct Sample s = shapePoint(c, tex, 0);
            ramsyscall_printf("A2 %d %d %d %d %d %d\n", kind, cx, s.min, s.med, s.max, s.base);
        }
    }
    unsigned full[4] = {0, 0, 1023, 511};
    setArea(full);
    setE1(0, 0, 0);
}

// Line tails: 64 steps visible along the major axis from A, then n more steps
// past the edge the tail leaves through. Prints
//   L4 slope dir exit order n min med max base
// slope 0 45 degrees, 1 2:1 (x-major), 2 1:2 (y-major). dir 0 down-right,
// 1 up-right. exit 0: the tail leaves through the right edge, 1: through the
// bottom (dir 0) or top (dir 1) edge. order 0 draws A first, 1 lists the far
// end first.
static unsigned buildTail(unsigned slope, unsigned dir, unsigned exit, unsigned order, unsigned n, unsigned *area) {
    int ax = 64, ay = dir ? 479 : 32, sy = dir ? -1 : 1;
    int steps = 63 + (int)n;
    // per major step: x-major lines move x by 1, y by 1 (45) or 1/2 (2:1);
    // the 1:2 line moves y by 1 and x by 1/2.
    int ex = slope == 2 ? steps / 2 : steps, ey = slope == 1 ? steps / 2 : steps;
    int vx = slope == 2 ? 63 / 2 : 63, vy = slope == 1 ? 63 / 2 : 63;
    int bx = ax + ex, by = ay + sy * ey;
    area[0] = 0, area[1] = 0, area[2] = 1023, area[3] = 511;
    if (exit == 0) {
        area[2] = ax + vx;
    } else if (dir == 0) {
        area[3] = ay + vy;
    } else {
        area[1] = ay - vy;
    }
    unsigned c = 0;
    s_cmd[c++] = 0x40000000 | s_colors[0];
    if (order) {
        s_cmd[c++] = vtx(bx, by);
        s_cmd[c++] = vtx(ax, ay);
    } else {
        s_cmd[c++] = vtx(ax, ay);
        s_cmd[c++] = vtx(bx, by);
    }
    return c;
}

static void lineTailArm(void) {
    static const uint16_t ns[] = {0, 1, 2, 4, 8, 16, 64, 128, 256};
    setE1(0, 0, 0);
    for (unsigned slope = 0; slope < 3; slope++)
        for (unsigned dir = 0; dir < 2; dir++)
            for (unsigned exit = 0; exit < 2; exit++)
                for (unsigned order = 0; order < 2; order++)
                    for (unsigned i = 0; i < sizeof(ns) / sizeof(ns[0]); i++) {
                        unsigned area[4];
                        unsigned c = buildTail(slope, dir, exit, order, ns[i], area);
                        setArea(area);
                        struct Sample s = shapePoint(c, 0, 0);
                        ramsyscall_printf("L4 %d %d %d %d %d %d %d %d %d\n", slope, dir, exit, order, ns[i], s.min,
                                          s.med, s.max, s.base);
                    }
    unsigned full[4] = {0, 0, 1023, 511};
    setArea(full);
}

static void round2Arms(void) {
    mappedArm();
    copyHeightArm();
    clipArm();
    interlaceArm();
    leftClipArm();
    areaSweepArm();
    lineClipArm();
    lineTailArm();
}

static void probeRevision(void) {
    gp0Fill(0, 0, 16, 16, 0x00f8f8);
    s_idx7Primed = readWord(0, 0);
    GPU_STATUS = 0x10000007;
    for (volatile int i = 0; i < 64; i++) {
    }
    s_idx7 = GPU_READ;
    ramsyscall_printf("REV idx7=%08x primed=%08x\n", s_idx7, s_idx7Primed);
}

static void runAll(void) {
    D_DPCR |= 0x00000800;
    D_DICR = 0;
    T2_MODE = 0;
    setupGpu();
    probeRevision();
    ramsyscall_printf("# P arm quad gouraud tex semi dither x w h min med max base list cold\n");
    for (unsigned quad = 0; quad < 2; quad++)
        for (unsigned g = 0; g < 2; g++)
            for (unsigned ti = 0; ti < 4; ti++)
                for (unsigned semi = 0; semi < 5; semi++)
                    for (unsigned d = 0; d < 2; d++) polyClass('M', quad, g, ti == 0 ? 0 : ti == 1 ? 4 : ti == 2 ? 8 : 15, semi, d);
    polyShapes(1, 0, 0, 0, 0);
    polyShapes(1, 1, 15, 1, 1);
    polyShapes(1, 0, 4, 0, 0);
    polyShapes(1, 0, 8, 0, 0);
    windowArm();
    zeroArm();
    ramsyscall_printf("# R arm size tex semi raw w h min med max base cold\n");
    for (unsigned ti = 0; ti < 4; ti++) {
        unsigned tex = ti == 0 ? 0 : ti == 1 ? 4 : ti == 2 ? 8 : 15;
        for (unsigned semi = 0; semi < 5; semi++)
            for (unsigned raw = 0; raw < (tex ? 2u : 1u); raw++) rectClass('M', tex, semi, raw);
    }
    ramsyscall_printf("# L arm kind dither semi segs len min med max base\n");
    for (unsigned kind = 0; kind < 4; kind++)
        for (unsigned semi = 0; semi < 5; semi++)
            for (unsigned o = 0; o < 4; o++)
                for (unsigned d = 0; d < 2; d++)
                    lineClass(kind | ((o & 1) ? LINE_SLANTED : 0) | ((o & 2) ? LINE_VERTICAL : 0), semi, d);
    fillClass();
    copyClass();
    xferClass('U', 0);
    xferClass('U', 1);
    xferClass('D', 0);
    xferClass('D', 1);
    uploadBlockSizes();
    GPU_STATUS = 0x03000001;
    polyClass('D', 1, 0, 0, 0, 0);
    polyClass('D', 1, 1, 15, 1, 1);
    polyClass('D', 1, 0, 4, 0, 0);
    rectClass('D', 0, 0, 0);
    rectClass('D', 15, 0, 1);
    GPU_STATUS = 0x03000000;
    gapArms();
    round2Arms();
    ramsyscall_printf(
        "SUMMARY classes=%d baddraw=%d badgrow=%d lines=%d linebaddraw=%d linebadgrow=%d lineunbuilt=%d readtimeouts=%d "
        "badoverlap=%d\n",
        s_classes, s_badDraw, s_badGrow, s_lineClasses, s_lineBadDraw, s_lineBadGrow, s_lineUnbuilt, s_readTimeouts,
        s_badOverlapControl);
}

static int lineWordsAtLen(unsigned kind, unsigned segs, unsigned len) {
    uint32_t out[LINE_MAX_WORDS + 4];
    for (unsigned i = 0; i < LINE_MAX_WORDS + 4; i++) out[i] = 0xdeadbeef;
    unsigned n = buildLineCommand(out, kind, len, segs);
    unsigned g = kind & LINE_GOURAUD, poly = kind & LINE_POLY;
    unsigned verts = poly ? segs + 1 : 2;
    unsigned want = 1 + verts + (g ? verts - 1 : 0) + (poly ? 1 : 0);
    if (n != want) return 0;
    unsigned op = 0x40 | (g ? 0x10 : 0) | (poly ? 0x08 : 0) | ((kind & LINE_SEMI) ? 0x02 : 0);
    if ((out[0] >> 24) != op) return 0;
    if ((out[0] & 0xffffff) == 0) return 0;
    unsigned major = len, minor = (kind & LINE_SLANTED) ? len / 2 : 0;
    unsigned ex = (kind & LINE_VERTICAL) ? minor : major, ey = (kind & LINE_VERTICAL) ? major : minor;
    for (unsigned v = 0; v < verts; v++) {
        unsigned at = 1 + v * (g ? 2 : 1);
        uint32_t vtx = (v & 1) ? ((ey << 16) | ex) : 0;
        if (out[at] != vtx) return 0;
        if (g && v > 0 && (out[at - 1] & 0xffffff) == 0) return 0;
    }
    if (poly && (out[n - 1] & 0xf000f000) != 0x50005000) return 0;
    if (out[n] != 0xdeadbeef) return 0;
    return 1;
}

static int lineWordsOk(unsigned kind, unsigned segs) {
    return lineWordsAtLen(kind, segs, 32) && lineWordsAtLen(kind, segs, 1) && lineWordsAtLen(kind, segs, 255);
}
)

CESTER_BEFORE_ALL(gputiming,
    s_interruptsWereEnabled = enterCriticalSection();
    IMASK = 0;
    runAll();
)

CESTER_AFTER_ALL(gputiming,
    D2_CHCR = 0x00000401;
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(everyClassDraws, gputiming,
    cester_assert_uint_ne(0, s_classes);
    cester_assert_uint_eq(0, s_readTimeouts);
    cester_assert_uint_eq(0, s_badDraw);
    cester_assert_uint_eq(0, s_badZero);
    cester_assert_uint_eq(0, s_badOverlapControl);
)

CESTER_TEST(uploadBlockSizesAreExact, gputiming,
    cester_assert_uint_eq(0, s_blockFails);
)

CESTER_MAYBE_TEST(timeGrowsWithSize, gputiming,
    cester_assert_uint_eq(0, s_badGrow);
)

CESTER_TEST(lineCommandsAreWellFormed, gputiming,
    for (unsigned variant = 0; variant < 8; variant++) {
        unsigned s = ((variant & 1) ? LINE_SEMI : 0) | ((variant & 2) ? LINE_SLANTED : 0) |
                     ((variant & 4) ? LINE_VERTICAL : 0);
        cester_assert_int_eq(1, lineWordsOk(s, 1));
        cester_assert_int_eq(1, lineWordsOk(s | LINE_GOURAUD, 1));
        cester_assert_int_eq(1, lineWordsOk(s | LINE_POLY, 2));
        cester_assert_int_eq(1, lineWordsOk(s | LINE_POLY, LINE_MAX_SEGS));
        cester_assert_int_eq(1, lineWordsOk(s | LINE_POLY | LINE_GOURAUD, 2));
        cester_assert_int_eq(1, lineWordsOk(s | LINE_POLY | LINE_GOURAUD, LINE_MAX_SEGS));
    }
)

CESTER_MAYBE_TEST(lineTimeGrowsWithLength, gputiming,
    cester_assert_uint_eq(0, s_lineUnbuilt);
    cester_assert_uint_eq(160, s_lineClasses);
    cester_assert_uint_eq(0, s_lineBadDraw);
    cester_assert_uint_eq(0, s_lineBadGrow);
)
