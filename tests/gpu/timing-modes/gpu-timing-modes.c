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
 * What changes the time the GPU takes to draw or to move data, apart from the
 * primitive and its size: the horizontal resolution, PAL or NTSC mode, the
 * size of the texture window, the mask bit settings for lines, and an odd X in
 * a transfer. The time per primitive class against size is in gpu/timing.
 *
 * A sample is the root counter 2 time (CPU cycles) from the first GP0 word
 * until GPUSTAT bits 26 and 28 both read 1. Each one starts at a fixed line of
 * the frame, so all samples of an arm meet the same part of the display. The
 * printed figures are min, median and max. The median time of the same number
 * of GP0(00h) words is taken off the median (net).
 *
 *   H res phase op min med max net   240x96 by operation, phase 0 in vblank, 1 in the display
 *   P pal class shape min med max net  drawing in NTSC and PAL mode
 *   W tex quad winw winh warm cold     128x128 in a texture window, net
 *   M kind len mask semi net           lines with GP0(E6h)
 *   U op x w h net                     transfers by X
 *   C sx dx w h net                    copies by X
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
#include "common/hardware/dma.h"
#include "common/hardware/irq.h"
#include "common/syscalls/syscalls.h"
#include "tests/gpu/common/gpu-readback.h"
#include "tests/gpu/timing/prim.h"
#include "tests/gpu/timing/prims.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
#define REPS 7
#define BACK 0x080808u
#define BACK_PIXEL 0x0421u
#define ARRAY(a) (sizeof(a) / sizeof(a[0]))

static uint32_t s_cmd[40];
static uint32_t s_big[240 * 128 / 2];
static uint32_t s_acc, s_prev;
static unsigned s_blankLines;  // from the vblank interrupt to the first displayed line
static unsigned s_noVblank, s_dmaStuck;
static int s_interruptsWereEnabled, s_v0, s_timeoutIsSeen;

static inline void tick(void) {
    uint32_t t = COUNTERS[2].value & 0xffff;
    s_acc += (t - s_prev) & 0xffff;
    s_prev = t;
}
static inline void startClock(void) {
    s_prev = COUNTERS[2].value & 0xffff;
    s_acc = 0;
}
static uint32_t stopClock(void) {
    unsigned polls = 0;
    while ((GPU_STATUS & 0x14000000) != 0x14000000) {
        tick();
        if (++polls > 2000000) {
            g_gpuTimeouts++;
            break;
        }
    }
    tick();
    return s_acc;
}

// Waits for the given line after the next vblank interrupt.
static void syncTo(unsigned line) {
    gpuWaitIdle();
    IREG = ~1u;
    unsigned polls = 0;
    while (!(IREG & 1)) {
        if (++polls > 1000000) {
            s_noVblank++;
            return;
        }
    }
    uint16_t start = COUNTERS[1].value;
    polls = 0;
    while ((uint16_t)(COUNTERS[1].value - start) < line) {
        if (++polls > 1000000) {
            s_noVblank++;
            return;
        }
    }
}

static void setMode(int pal, uint32_t bits) {
    unsigned y1 = pal ? 0x23 : 0x10, y2 = pal ? 0x123 : 0x100;
    s_blankLines = pal ? 58 : 23;
    GPU_STATUS = 0x06000000 | 0x260 | (0xc60 << 12);
    GPU_STATUS = 0x07000000 | y1 | (y2 << 10);
    GPU_STATUS = 0x08000000 | (pal ? 8 : 0) | bits;
    GPU_STATUS = 0x03000000;
    syncTo(1);
    syncTo(1);
}

static void fill(int x, int y, int w, int h, uint32_t c) {
    gpuWaitIdle();
    GPU_DATA = 0x02000000 | c;
    GPU_DATA = gpuXY(x, y);
    GPU_DATA = gpuXY(w, h);
    gpuWaitIdle();
}

static uint32_t timeCmd(unsigned n) {
    startClock();
    for (unsigned i = 0; i < n; i++) GPU_DATA = s_cmd[i];
    return stopClock();
}

static uint32_t timeNops(unsigned n) {
    gpuWaitIdle();
    startClock();
    for (unsigned i = 0; i < n; i++) GPU_DATA = 0;
    return stopClock();
}

static void header(uint32_t op, int x, int y, int w, int h) {
    GPU_DATA = op;
    GPU_DATA = gpuXY(x, y);
    GPU_DATA = gpuXY(w, h);
}

// GP0(A0h) or GP0(C0h) by DMA2 in blocks of 16 words.
static uint32_t timeDma(int up, int x, int y, int w, int h) {
    unsigned words = w * h / 2;
    startClock();
    header(up ? 0xa0000000 : 0xc0000000, x, y, w, h);
    if (!up) gpuWaitFor(0x08000000);
    GPU_STATUS = up ? 0x04000002 : 0x04000003;
    DMA_CTRL[DMA_GPU].MADR = (uint32_t)s_big & 0xffffff;
    DMA_CTRL[DMA_GPU].BCR = 16 | ((words / 16) << 16);
    DMA_CTRL[DMA_GPU].CHCR = up ? 0x01000201 : 0x01000200;
    unsigned polls = 0;
    while (DMA_CTRL[DMA_GPU].CHCR & 0x01000000) {
        tick();
        if (++polls > 2000000) {
            s_dmaStuck++;
            DMA_CTRL[DMA_GPU].CHCR = 0;
            GPU_STATUS = 0x01000000;
            break;
        }
    }
    GPU_STATUS = 0x04000001;
    return stopClock();
}

enum { OP_UP, OP_DOWN, OP_COPY, OP_FILL, OP_RECT, OPS };
static const char *const s_opNames[OPS] = {"A0h-dma", "C0h-dma", "80h", "02h", "60h"};

static uint32_t timeOp(int op, int x, int w, int h) {
    switch (op) {
        case OP_UP:
        case OP_DOWN:
            return timeDma(op == OP_UP, x, 256, w, h);

        case OP_COPY:
            s_cmd[0] = 0x80000000;
            s_cmd[1] = gpuXY(x, 256);
            s_cmd[2] = gpuXY(x + 256, 256);
            s_cmd[3] = gpuXY(w, h);
            return timeCmd(4);
        case OP_FILL:
        default:
            s_cmd[0] = op == OP_FILL ? 0x02402010 : 0x60402010;
            s_cmd[1] = gpuXY(x, 256);
            s_cmd[2] = gpuXY(w, h);
            return timeCmd(3);
    }
}

typedef struct {
    uint32_t min, med, max, net;
} Sample;

static Sample finish(uint32_t *t, unsigned words) {
    uint32_t b[REPS];
    for (int r = 0; r < REPS; r++) b[r] = timeNops(words);
    for (int k = 0; k < 2; k++) {
        uint32_t *v = k ? b : t;
        for (int i = 1; i < REPS; i++) {
            uint32_t x = v[i];
            int j = i - 1;
            for (; j >= 0 && v[j] > x; j--) v[j + 1] = v[j];
            v[j + 1] = x;
        }
    }
    Sample s = {t[0], t[REPS / 2], t[REPS - 1], t[REPS / 2] - b[REPS / 2]};
    return s;
}

// Horizontal resolution.
static const struct {
    uint8_t bits;
    uint16_t name;
} s_res[] = {{0, 256}, {1, 320}, {0x40, 368}, {2, 512}, {3, 640}, {0x13, 641}};
#define N_RES ARRAY(s_res)
static uint32_t s_h[N_RES][2][OPS];

static void resolutionArm(void) {
    for (unsigned i = 0; i < N_RES; i++) {
        setMode(0, s_res[i].bits);
        for (int phase = 0; phase < 2; phase++) {
            for (int op = 0; op < OPS; op++) {
                uint32_t t[REPS];
                for (int r = 0; r < REPS; r++) {
                    syncTo(phase ? 60 : 1);
                    t[r] = timeOp(op, 0, 240, 96);
                }
                Sample s = finish(t, op == OP_COPY ? 4 : 3);
                s_h[i][phase][op] = s.net;
                ramsyscall_printf("H %d %d %s %d %d %d %d\n", s_res[i].name, phase, s_opNames[op], s.min, s.med, s.max, s.net);
            }
        }
    }
}

static void setE1(unsigned tex, unsigned semi) {
    gpuWaitIdle();
    GPU_DATA = 0xe1000400 | (abr(semi) << 5) | (tex ? tpageX(tex) | (tdepth(tex) << 7) : 0);
    gpuWaitIdle();
}

static uint32_t windowSize(unsigned w, unsigned h) {
    return 0xe2000000 | ((32 - w / 8) & 31) | (((32 - h / 8) & 31) << 5);
}

static void clearCache(void) {
    gpuWaitIdle();
    GPU_DATA = 0x01000000;
    gpuWaitIdle();
}

// PAL and NTSC mode. kind 0 triangle, 1 quad, 2 rectangle, 3 line, 4 an operation of the list above.
static const struct {
    uint8_t kind, gouraud, tex, semi, cold;
    const char *name;
} s_cls[] = {
    {0, 0, 0, 0, 0, "tri"},        {0, 1, 0, 0, 0, "tri-g"},     {1, 0, 0, 0, 0, "quad"},
    {1, 1, 0, 1, 0, "quad-g-semi"}, {1, 0, 4, 0, 1, "quad-4bpp"}, {1, 0, 15, 1, 1, "quad-15bpp-semi"},
    {2, 0, 0, 0, 0, "rect"},       {2, 0, 0, 1, 0, "rect-semi"}, {2, 0, 8, 0, 1, "rect-8bpp"},
    {3, 0, 0, 0, 0, "line-h"},     {3, LINE_SLANTED, 0, 0, 0, "line-2:1"}, {3, LINE_VERTICAL, 0, 0, 0, "line-v"},
    {4, OP_UP, 0, 0, 0, "A0h"},    {4, OP_DOWN, 0, 0, 0, "C0h"}, {4, OP_COPY, 0, 0, 0, "80h"},
    {4, OP_FILL, 0, 0, 0, "02h"},
};
#define N_CLS ARRAY(s_cls)
static uint32_t s_p[2][N_CLS][2];
static int s_palRuns;

static void palArm(void) {
    static const uint8_t shape[2][2] = {{240, 64}, {64, 240}};
    for (int pal = 0; pal < 2; pal++) {
        unsigned missed = s_noVblank;
        setMode(pal, 1);
        if (pal) {
            // Some NTSC consoles, at least one SCPH-1001, have no video timing in PAL mode.
            syncTo(1);
            s_palRuns = s_noVblank == missed;
            s_noVblank = missed;
            ramsyscall_printf("PAL mode has a vblank: %d\n", s_palRuns);
            if (!s_palRuns) break;
        }
        for (unsigned i = 0; i < N_CLS; i++) {
            setE1(s_cls[i].tex, s_cls[i].semi);
            for (int sh = 0; sh < 2; sh++) {
                unsigned w = shape[sh][0], h = shape[sh][1], n = 0;
                if (s_cls[i].kind < 2) {
                    n = buildPoly(s_cmd, s_cls[i].kind, s_cls[i].gouraud, s_cls[i].tex, s_cls[i].semi, 0, w, h);
                } else if (s_cls[i].kind == 2) {
                    n = buildRect(s_cmd, 0, s_cls[i].tex, s_cls[i].semi, 0, w, h);
                } else if (s_cls[i].kind == 3) {
                    n = buildLineCommand(s_cmd, s_cls[i].gouraud, w, 1);
                }
                uint32_t t[REPS];
                for (int r = 0; r < REPS; r++) {
                    if (s_cls[i].cold) clearCache();
                    syncTo(s_blankLines + 20);
                    t[r] = n ? timeCmd(n) : timeOp(s_cls[i].gouraud, 0, w, h);
                }
                Sample s = finish(t, n ? n : 3);
                s_p[pal][i][sh] = s.net;
                ramsyscall_printf("P %d %s %dx%d %d %d %d %d\n", pal, s_cls[i].name, w, h, s.min, s.med, s.max, s.net);
            }
        }
    }
    setMode(0, 1);
}

// Texture windows. The last entry is no window at all.
static const uint16_t s_win[][2] = {{8, 8},    {16, 16},  {32, 32},   {64, 32},   {32, 64},
                                    {64, 64},  {128, 32}, {128, 64},  {32, 128},  {64, 128},
                                    {128, 128}, {256, 256}};
#define N_WIN ARRAY(s_win)
static const uint8_t s_tex[3] = {4, 8, 15};
static uint32_t s_w[3][2][N_WIN][2];

static void windowArm(void) {
    for (int ti = 0; ti < 3; ti++) {
        for (int quad = 0; quad < 2; quad++) {
            for (unsigned i = 0; i < N_WIN; i++) {
                setE1(s_tex[ti], 0);
                GPU_DATA = windowSize(s_win[i][0], s_win[i][1]);
                unsigned n = quad ? buildPoly(s_cmd, 1, 0, s_tex[ti], 0, 0, 128, 128)
                                  : buildRect(s_cmd, 0, s_tex[ti], 0, 1, 128, 128);
                uint32_t warm[REPS];
                uint32_t cold[REPS];
                for (int r = 0; r < REPS; r++) {
                    clearCache();
                    syncTo(30);
                    cold[r] = timeCmd(n);
                    warm[r] = timeCmd(n);
                }
                s_w[ti][quad][i][0] = finish(warm, n).net;
                s_w[ti][quad][i][1] = finish(cold, n).net;
                ramsyscall_printf("W %d %d %d %d %d %d\n", s_tex[ti], quad, s_win[i][0], s_win[i][1],
                                  s_w[ti][quad][i][0], s_w[ti][quad][i][1]);
            }
        }
    }
    gpuWaitIdle();
    GPU_DATA = 0xe2000000;
}

// Lines with GP0(E6h) set. Mask 6 is GP0(E6h)=2 over pixels that all have the mask bit.
static const uint8_t s_lines[] = {0, LINE_GOURAUD, LINE_SLANTED, LINE_VERTICAL | LINE_SLANTED, LINE_VERTICAL};
#define N_LINES ARRAY(s_lines)
static const uint8_t s_masks[] = {0, 1, 2, 3, 6};
#define N_MASKS ARRAY(s_masks)
static uint32_t s_m[N_LINES][2][2][N_MASKS];
static unsigned s_maskWorks;

static void maskArm(void) {
    static const uint8_t lens[2] = {64, 255};
    for (unsigned k = 0; k < N_LINES; k++) {
        for (int semi = 0; semi < 2; semi++) {
            setE1(0, semi);
            for (int l = 0; l < 2; l++) {
                for (unsigned m = 0; m < N_MASKS; m++) {
                    unsigned n = buildLineCommand(s_cmd, s_lines[k] | (semi ? LINE_SEMI : 0), lens[l], 1);
                    uint16_t px[2];
                    uint32_t t[REPS];
                    for (int r = 0; r < REPS; r++) {
                        fill(0, 0, 256, 256, BACK);
                        if (s_masks[m] == 6) {
                            GPU_DATA = 0xe6000001;
                            GPU_DATA = 0x60000000;
                            GPU_DATA = 0;
                            GPU_DATA = gpuXY(256, 256);
                        }
                        gpuWaitIdle();
                        GPU_DATA = 0xe6000000 | (s_masks[m] & 3);
                        syncTo(30);
                        t[r] = timeCmd(n);
                    }
                    GPU_DATA = 0xe6000000;
                    gpuRead(0, 0, 2, 1, px);
                    // The first pixel: drawn, drawn with the mask bit, or left alone.
                    int good = s_masks[m] == 6 ? px[0] == 0x8000
                                               : px[0] != BACK_PIXEL && (px[0] >> 15) == (s_masks[m] & 1);
                    s_maskWorks += good;
                    uint32_t net = finish(t, n).net;
                    s_m[k][semi][l][m] = net;
                    ramsyscall_printf("M %d %d %d %d %d px=%04x ok=%d\n", s_lines[k], lens[l], s_masks[m], semi, net, px[0], good);
                }
            }
        }
    }
}

// Transfers and copies by X.
static const uint8_t s_x[] = {0, 1, 2, 3, 15, 16, 31};
#define N_X ARRAY(s_x)
static const uint8_t s_width[] = {16, 17, 32, 64, 224};
#define N_WIDTH ARRAY(s_width)
static uint32_t s_u[2][N_WIDTH][N_X];
static const uint8_t s_cx[][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}, {2, 0}, {0, 2}, {3, 0}, {0, 3},
                                  {7, 0}, {0, 7}, {15, 0}, {0, 15}, {16, 16}, {31, 0}, {0, 31}, {17, 30}};
#define N_CX ARRAY(s_cx)
static uint32_t s_c[N_WIDTH][N_CX];
static unsigned s_transferWrong;

static void oddArm(void) {
    for (int op = OP_UP; op <= OP_DOWN; op++) {
        for (unsigned w = 0; w < N_WIDTH; w++) {
            for (unsigned x = 0; x < N_X; x++) {
                uint32_t t[REPS];
                for (int r = 0; r < REPS; r++) {
                    for (int i = 0; i < 240 * 128 / 2; i++) s_big[i] = 0x7c1f03e0u ^ ((i + r) * 0x00210021u);
                    if (op == OP_DOWN) timeDma(1, s_x[x], 256, s_width[w], 128);
                    if (op == OP_DOWN) s_big[0] = s_big[1] = 0;
                    syncTo(30);
                    t[r] = timeOp(op, s_x[x], s_width[w], 128);
                    uint32_t want = 0x7c1f03e0u ^ (r * 0x00210021u);
                    uint16_t px[2];
                    gpuRead(s_x[x], 256, 2, 1, px);
                    if ((px[0] | ((uint32_t)px[1] << 16)) != want || s_big[0] != want) s_transferWrong++;
                }
                s_u[op][w][x] = finish(t, 3).net;
                ramsyscall_printf("U %s %d %d 128 %d\n", s_opNames[op], s_x[x], s_width[w], s_u[op][w][x]);
            }
        }
    }
    for (unsigned w = 0; w < N_WIDTH; w++) {
        for (unsigned i = 0; i < N_CX; i++) {
            uint32_t t[REPS];
            for (int r = 0; r < REPS; r++) {
                syncTo(30);
                s_cmd[0] = 0x80000000;
                s_cmd[1] = gpuXY(s_cx[i][0], 256);
                s_cmd[2] = gpuXY(s_cx[i][1] + 256, 256);
                s_cmd[3] = gpuXY(s_width[w], 128);
                t[r] = timeCmd(4);
            }
            s_c[w][i] = finish(t, 4).net;
            ramsyscall_printf("C %d %d %d 128 %d\n", s_cx[i][0], s_cx[i][1], s_width[w], s_c[w][i]);
        }
    }
}

// b is a, give or take two percent and a few polls.
static int same(uint32_t a, uint32_t b) {
    uint32_t slack = a / 50 + 50;
    return b + slack >= a && b <= a + slack;
}

// How much longer b is than a, in tenths of a percent.
static int slower(uint32_t a, uint32_t b) { return ((int)b - (int)a) * 1000 / (int)a; }

static void uploadTextures(void) {
    static uint16_t row[256];
    for (int y = 0; y < 256; y++) {
        for (int x = 0; x < 256; x++) row[x] = 0x8001 | (x * 0x0843 + y * 0x1086);
        gpuUpload(TP4_X, y, 256, 1, row, 0);
        gpuUpload(TP15_X, y, 256, 1, row, 0);
    }
    gpuUpload(512, CLUT4_Y, 256, 1, row, 0);
    gpuUpload(512, CLUT8_Y, 256, 1, row, 0);
}
)

CESTER_BEFORE_ALL(timingmodes,
    s_interruptsWereEnabled = enterCriticalSection();
    IMASK = 0;
    DPCR |= 0x00000800;
    GPU_STATUS = 0x00000000;
    s_v0 = (GPU_STATUS & 0x2000) == 0;
    gpuBasicSetup();
    s_timeoutIsSeen = gpuTimeoutIsSeen();
    COUNTERS[1].mode = 0x0100;
    COUNTERS[2].mode = 0;
    uploadTextures();
    resolutionArm();
    palArm();
    windowArm();
    maskArm();
    oddArm();
    ramsyscall_printf("END v0=%d novblank=%d dmastuck=%d timeouts=%d wrong=%d mask=%d\n", s_v0, s_noVblank,
                      s_dmaStuck, g_gpuTimeouts, s_transferWrong, s_maskWorks);
)

CESTER_AFTER_ALL(timingmodes,
    DMA_CTRL[DMA_GPU].CHCR = 0;
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(noTimeouts, timingmodes,
    cester_assert_int_eq(1, s_timeoutIsSeen);
    cester_assert_uint_eq(0, g_gpuTimeouts);
    cester_assert_uint_eq(0, s_dmaStuck);
    cester_assert_uint_eq(0, s_noVblank);
)

// In vblank the horizontal resolution does not matter. On v0 it does not
// matter in the display either.
CESTER_MAYBE_TEST(resolutionDoesNotMatterInVblank, timingmodes,
    for (unsigned i = 0; i < N_RES; i++) {
        for (int op = 0; op < OPS; op++) {
            cester_assert_uint_ge(s_h[i][0][op], 1000);
            cester_assert_int_eq(1, same(s_h[0][0][op], s_h[i][0][op]));
            if (s_v0) cester_assert_int_eq(1, same(s_h[0][0][op], s_h[i][1][op]));
        }
    }
)

// On v2 the display takes VRAM time from the drawing: more at 640 pixels and
// 24bpp than at 256, and next to nothing from the DMA transfers.
CESTER_MAYBE_TEST(displaySlowsDownV2, timingmodes,
    if (!s_v0) {
        for (unsigned i = 0; i < N_RES; i++) {
            for (int op = 0; op < OPS; op++) {
                int extra = slower(s_h[i][0][op], s_h[i][1][op]);
                cester_assert_int_ge(extra, (op >= OP_COPY ? 15 : -5));
                cester_assert_int_le(extra, (op == OP_FILL ? 300 : op >= OP_COPY ? 130 : 30));
            }
        }
        for (int op = OP_COPY; op < OPS; op++) {
            cester_assert_int_ge(slower(s_h[0][1][op], s_h[N_RES - 1][1][op]), 30);
        }
    }
)

CESTER_MAYBE_TEST(palIsAsFastAsNtsc, timingmodes,
    for (unsigned i = 0; i < N_CLS; i++) {
        for (int sh = 0; sh < 2; sh++) {
            cester_assert_uint_ge(s_p[0][i][sh], 100);
            if (s_palRuns) cester_assert_int_eq(1, same(s_p[0][i][sh], s_p[1][i][sh]));
        }
    }
)

// A window that fits in a cache block, 64x64 texels at 4bpp, 64x32 at 8bpp and
// 32x32 at 15bpp, costs the same on the second draw as one of 8x8. A larger one
// has to load texels again.
CESTER_MAYBE_TEST(windowsUpToACacheBlockAreCached, timingmodes,
    static const uint8_t height[3] = {64, 32, 32};
    static const uint8_t width[3] = {64, 64, 32};
    for (int ti = 0; ti < 3; ti++) {
        for (int quad = 0; quad < 2; quad++) {
            for (unsigned i = 0; i < N_WIN; i++) {
                uint32_t warm = s_w[ti][quad][i][0];
                if (s_win[i][0] <= width[ti] && s_win[i][1] <= height[ti]) {
                    cester_assert_int_eq(1, same(s_w[ti][quad][0][0], warm));
                } else {
                    cester_assert_int_ge(slower(s_w[ti][quad][0][0], warm), 100);
                }
            }
        }
    }
)

// With the mask check on, an opaque line takes as long as a semi-transparent
// one, drawn or not. Setting the mask bit costs nothing.
CESTER_MAYBE_TEST(maskCheckCostsWhatSemiTransparencyDoes, timingmodes,
    cester_assert_uint_eq(N_LINES * 4 * N_MASKS, s_maskWorks);
    for (unsigned k = 0; k < N_LINES; k++) {
        for (int l = 0; l < 2; l++) {
            uint32_t opaque = s_m[k][0][l][0];
            uint32_t semi = s_m[k][1][l][0];
            cester_assert_int_eq(1, same(opaque, s_m[k][0][l][1]));
            for (int m = 2; m < 5; m++) cester_assert_int_eq(1, same(semi, s_m[k][0][l][m]));
            for (int m = 1; m < 5; m++) cester_assert_int_eq(1, same(semi, s_m[k][1][l][m]));
        }
        // The slanted and vertical lines, 255 pixels.
        if (k >= 2) cester_assert_int_ge(slower(s_m[k][0][1][0], s_m[k][0][1][2]), 200);
    }
)

CESTER_TEST(transfersArrive, timingmodes,
    cester_assert_uint_eq(0, s_transferWrong);
)

// An odd X slows down the narrow transfers of the v2 GPU: uploads by one or two
// percent, and copies to an odd X by about four to six. On the v0 GPU it makes
// no difference.
CESTER_MAYBE_TEST(oddXIsSlowerOnV2, timingmodes,
    for (unsigned w = 0; w < N_WIDTH; w++) {
        for (unsigned x = 0; x < N_X; x++) {
            int odd = s_x[x] & 1;
            if (s_v0 || !odd || s_width[w] == 224) cester_assert_int_eq(1, same(s_u[OP_UP][w][0], s_u[OP_UP][w][x]));
            cester_assert_int_eq(1, same(s_u[OP_DOWN][w][0], s_u[OP_DOWN][w][x]));
            if (!s_v0 && odd && s_width[w] == 32) cester_assert_int_ge(slower(s_u[OP_UP][w][0], s_u[OP_UP][w][x]), 4);
        }
        for (unsigned i = 0; i < N_CX; i++) {
            int odd = (s_cx[i][0] | s_cx[i][1]) & 1;
            if (s_v0 || !odd || s_width[w] == 224) cester_assert_int_eq(1, same(s_c[w][0], s_c[w][i]));
            if (!s_v0 && (s_cx[i][1] & 1) && s_width[w] == 32) cester_assert_int_ge(slower(s_c[w][0], s_c[w][i]), 20);
        }
    }
)
