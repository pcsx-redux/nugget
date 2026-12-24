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
 * The width of a GP0(02h) fill around 400h. Each arm uploads two whole rows
 * where every pixel holds its own X, fills the first row from X=0, and reads
 * both back: the fill colour has to run from X=0 without a gap, and all other
 * pixels have to be as uploaded.
 * The low 4 bits of the X position are ignored, but on the v0 GPU all four set
 * sends every second pixel to the wrong place: a second set of arms fills 4 rows
 * and compares each pixel with the expected pattern.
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
#define SEED(x) (0x4000 | (x))
#define FILLC 0x001f

static const uint16_t s_w[] = {0x000, 0x001, 0x010, 0x3ef, 0x3f0, 0x3f1, 0x3ff, 0x400, 0x401, 0x410};
enum { W000, W001, W010, W3EF, W3F0, W3F1, W3FF, W400, W401, W410 };
#define N (sizeof(s_w) / sizeof(s_w[0]))
static uint16_t s_span[N];  // fill colour, counted from X=0 to the first other pixel
static uint16_t s_kept[N];  // as uploaded, in both rows
static uint16_t s_buf[1024];
static int s_interruptsWereEnabled;
static int s_timeoutIsSeen;

static void run(int i) {
    uint16_t w = s_w[i];
    ramsyscall_printf("RUN xsiz=%03x\n", w);
    for (int x = 0; x < 1024; x++) s_buf[x] = SEED(x);
    gpuUpload(0, 0, 1024, 1, s_buf, 0);
    gpuUpload(0, 1, 1024, 1, s_buf, 0);
    gpuWaitIdle();
    GPU_DATA = 0x02000000 | (FILLC << 3);  // red, 8:8:8 -> 5:5:5
    GPU_DATA = gpuXY(0, 0);
    GPU_DATA = gpuXY(w, 1);
    gpuWaitIdle();
    unsigned span = 0;
    unsigned kept = 0;
    uint16_t col0 = 0;
    for (int y = 0; y < 2; y++) {
        gpuRead(0, y, 1024, 1, s_buf);
        if (y == 0) {
            col0 = s_buf[0];
            while (span < 1024 && s_buf[span] == FILLC) span++;
        }
        for (int x = 0; x < 1024; x++) kept += s_buf[x] == SEED(x);
    }
    s_span[i] = span;
    s_kept[i] = kept;
    ramsyscall_printf("RESULT xsiz=%03x span=%d kept=%d col0=%04x\n", w, span, kept, col0);
}

// Fills that start at X with its low 4 bits set or not, 4 rows high.
#define FX_ROWS 4
#define FX_Y 8
typedef struct {
    uint16_t x, w;
} FillX;
static const FillX s_fx[] = {{0x001, 32}, {0x002, 32}, {0x003, 32}, {0x004, 32}, {0x005, 32}, {0x006, 32}, {0x007, 32},
                             {0x008, 32}, {0x009, 32}, {0x00a, 32}, {0x00b, 32}, {0x00c, 32}, {0x00d, 32}, {0x00e, 32},
                             {0x010, 32}, {0x01e, 32}, {0x017, 16}, {0x00f, 32}, {0x01f, 32}, {0x02f, 16}, {0x3f7, 32},
                             {0x3ff, 32}};
// From FX_ALLSET on the low 4 bits are all set, from FX_EDGE on the fill also passes the right edge of VRAM.
enum { FX_ALLSET = 17, FX_EDGE = 20 };
#define FXN (sizeof(s_fx) / sizeof(s_fx[0]))
static uint16_t s_plain[FXN];    // pixels that fit a fill from X AND 3F0h
static uint16_t s_swapped[FXN];  // pixels that fit the v0 pattern
static uint16_t s_filled[FXN];
static uint32_t s_columns[FXN][3];  // first row, columns 0-95, bit 0 first
static int s_v0;

// v0 with all 4 bits set: the odd columns are where they should be, the even
// ones 16 pixels further right.
static int inPlain(const FillX *f, int x) { return ((x - (f->x & 0x3f0)) & 0x3ff) < f->w; }
static int inSwapped(const FillX *f, int x) {
    int c = (x - (f->x & 0x3f0)) & 0x3ff;
    return (c & 1) ? c < f->w : c >= 16 && c < f->w + 16;
}

static void runX(int i) {
    const FillX *f = &s_fx[i];
    ramsyscall_printf("RUN x=%03x xsiz=%02x\n", f->x, f->w);
    for (int x = 0; x < 1024; x++) s_buf[x] = SEED(x);
    for (int y = -1; y <= FX_ROWS; y++) gpuUpload(0, FX_Y + y, 1024, 1, s_buf, 0);
    GPU_DATA = 0x02000000 | (FILLC << 3);
    GPU_DATA = gpuXY(f->x, FX_Y);
    GPU_DATA = gpuXY(f->w, FX_ROWS);
    gpuWaitIdle();
    for (int y = -1; y <= FX_ROWS; y++) {
        int in = y >= 0 && y < FX_ROWS;
        gpuRead(0, FX_Y + y, 1024, 1, s_buf);
        for (int x = 0; x < 1024; x++) {
            s_plain[i] += s_buf[x] == (in && inPlain(f, x) ? FILLC : SEED(x));
            s_swapped[i] += s_buf[x] == (in && inSwapped(f, x) ? FILLC : SEED(x));
            s_filled[i] += s_buf[x] == FILLC;
            if (y == 0 && x < 96 && s_buf[x] == FILLC) s_columns[i][x >> 5] |= 1u << (x & 31);
        }
    }
    ramsyscall_printf("RESULT x=%03x plain=%d swapped=%d filled=%d columns=%08x %08x %08x\n", f->x, s_plain[i], s_swapped[i],
                      s_filled[i], s_columns[i][0], s_columns[i][1], s_columns[i][2]);
}

static void assertWidth(int i, unsigned width) {
    cester_assert_uint_eq(width, s_span[i]);
    cester_assert_uint_eq(2048 - width, s_kept[i]);
}
)

CESTER_BEFORE_ALL(fillwidth,
    s_interruptsWereEnabled = enterCriticalSection();
    GPU_STATUS = 0x00000000;
    s_v0 = (GPU_STATUS & 0x2000) == 0;
    gpuBasicSetup();
    s_timeoutIsSeen = gpuTimeoutIsSeen();
    for (unsigned i = 0; i < N; i++) run(i);
    for (unsigned i = 0; i < FXN; i++) runX(i);
)

CESTER_AFTER_ALL(fillwidth,
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

// Every wait ended, every read delivered its data, and a wait that cannot end
// is counted.
CESTER_TEST(noTimeouts, fillwidth,
    cester_assert_int_eq(1, s_timeoutIsSeen);
    cester_assert_uint_eq(0, g_gpuTimeouts);
    cester_assert_uint_eq((N * 2) + FXN * (FX_ROWS + 2), g_gpuReads);
)

// 3EFh rounds up to 3F0h, which is taken as it is.
CESTER_TEST(roundsToMultipleOf16, fillwidth,
    assertWidth(W3EF, 1008);
    assertWidth(W3F0, 1008);
)

// 3F1h..3FFh round up to 400h, filling the full 1024-pixel width.
CESTER_TEST(roundsUpToFullWidth, fillwidth,
    assertWidth(W3F1, 1024);
    assertWidth(W3FF, 1024);
)

// Only the low 10 bits count, so 400h is 0 and fills nothing, as 000h does.
CESTER_TEST(fourHundredFillsNothing, fillwidth,
    assertWidth(W000, 0);
    assertWidth(W400, 0);
)

// 401h is 1 and rounds up to 10h; 410h is 10h.
CESTER_TEST(aboveFourHundredWraps, fillwidth,
    assertWidth(W001, 16);
    assertWidth(W010, 16);
    assertWidth(W401, 16);
    assertWidth(W410, 16);
)

#define ALL_PIXELS (1024 * (FX_ROWS + 2))

// The low 4 bits of X are ignored: the fill starts at X AND 3F0h.
CESTER_TEST(xLowBitsIgnored, fillwidth,
    for (int i = 0; i < FX_ALLSET; i++) {
        cester_assert_uint_eq(ALL_PIXELS, s_plain[i]);
        cester_assert_uint_eq(s_fx[i].w * FX_ROWS, s_filled[i]);
    }
)

// With all 4 bits set the v0 GPU puts the even columns 16 pixels too far right.
// The v2 GPU ignores the bits as before.
CESTER_TEST(xLowBitsAllSet, fillwidth,
    for (unsigned i = FX_ALLSET; i < FX_EDGE; i++) {
        cester_assert_uint_eq(ALL_PIXELS, s_v0 ? s_swapped[i] : s_plain[i]);
        cester_assert_uint_eq(s_fx[i].w * FX_ROWS, s_filled[i]);
    }
    // X=1Fh, 32 pixels.
    cester_assert_uint_eq(s_v0 ? 0xaaaa0000 : 0xffff0000, s_columns[FX_ALLSET + 1][0]);
    cester_assert_uint_eq(s_v0 ? 0x5555ffff : 0x0000ffff, s_columns[FX_ALLSET + 1][1]);
    cester_assert_uint_eq(0, s_columns[FX_ALLSET + 1][2]);
)

// The same at X=3F7h and 3FFh: the fill goes on at X=0. Redux stops at the right edge.
CESTER_MAYBE_TEST(xLowBitsAtTheRightEdge, fillwidth,
    cester_assert_uint_eq(ALL_PIXELS, s_plain[FX_EDGE]);
    cester_assert_uint_eq(0x0000ffff, s_columns[FX_EDGE][0]);
    cester_assert_uint_eq(ALL_PIXELS, s_v0 ? s_swapped[FXN - 1] : s_plain[FXN - 1]);
    cester_assert_uint_eq(s_fx[FXN - 1].w * FX_ROWS, s_filled[FXN - 1]);
    cester_assert_uint_eq(s_v0 ? 0x5555ffff : 0x0000ffff, s_columns[FXN - 1][0]);
)
