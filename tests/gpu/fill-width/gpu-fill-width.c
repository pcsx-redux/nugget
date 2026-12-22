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
 * The width of a GP0(02h) fill around 400h. Each arm clears two whole rows to
 * another colour, fills one row from X=0, and counts the pixels that changed.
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
#define SENT 0x7fff
#define FILLC 0x001f

static const uint16_t s_w[] = {0x010, 0x3ef, 0x3f0, 0x3f1, 0x3ff, 0x400, 0x401, 0x410};
#define N (sizeof(s_w) / sizeof(s_w[0]))
static uint16_t s_span[N];
static uint16_t s_buf[1024];
static int s_interruptsWereEnabled;

static void run(int i) {
    uint16_t w = s_w[i];
    ramsyscall_printf("RUN xsiz=%03x\n", w);
    gpuUpload(0, 0, 1024, 2, 0, SENT);
    gpuWaitIdle();
    GPU_DATA = 0x02000000 | (FILLC << 3);  // red, 8:8:8 -> 5:5:5
    GPU_DATA = gpuXY(0, 0);
    GPU_DATA = gpuXY(w, 1);
    gpuWaitIdle();
    gpuRead(0, 0, 1024, 1, s_buf);
    unsigned span = 0;
    for (int x = 0; x < 1024; x++)
        if (s_buf[x] != SENT) span++;
    // The first column left alone.
    unsigned first = 1024;
    for (int x = 0; x < 1024; x++)
        if (s_buf[x] == SENT) {
            first = x;
            break;
        }
    s_span[i] = span;
    ramsyscall_printf("RESULT xsiz=%03x span=%d firstGap=%d col0=%04x\n", w, span, first, s_buf[0]);
}
)

CESTER_BEFORE_ALL(fillwidth,
    s_interruptsWereEnabled = enterCriticalSection();
    gpuBasicSetup();
    for (unsigned i = 0; i < N; i++) run(i);
)

CESTER_AFTER_ALL(fillwidth,
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(noTimeouts, fillwidth,
    cester_assert_uint_eq(0, g_gpuTimeouts);
)

// 3EFh rounds up to 3F0h, which is taken as it is.
CESTER_TEST(roundsToMultipleOf16, fillwidth,
    cester_assert_uint_eq(1008, s_span[1]);
    cester_assert_uint_eq(1008, s_span[2]);
)

// 3F1h..3FFh round up to 400h, filling the full 1024-pixel width.
CESTER_TEST(roundsUpToFullWidth, fillwidth,
    cester_assert_uint_eq(1024, s_span[3]);
    cester_assert_uint_eq(1024, s_span[4]);
)

// Only the low 10 bits count, so 400h is 0 and fills nothing.
CESTER_TEST(fourHundredFillsNothing, fillwidth,
    cester_assert_uint_eq(0, s_span[5]);
)

// 401h is 1 and rounds up to 10h; 410h is 10h.
CESTER_TEST(aboveFourHundredWraps, fillwidth,
    cester_assert_uint_eq(16, s_span[0]);
    cester_assert_uint_eq(16, s_span[6]);
    cester_assert_uint_eq(16, s_span[7]);
)
