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
 */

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

static void assertWidth(int i, unsigned width) {
    cester_assert_uint_eq(width, s_span[i]);
    cester_assert_uint_eq(2048 - width, s_kept[i]);
}
)

CESTER_BEFORE_ALL(fillwidth,
    s_interruptsWereEnabled = enterCriticalSection();
    gpuBasicSetup();
    s_timeoutIsSeen = gpuTimeoutIsSeen();
    for (unsigned i = 0; i < N; i++) run(i);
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
    cester_assert_uint_eq((N * 2), g_gpuReads);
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
