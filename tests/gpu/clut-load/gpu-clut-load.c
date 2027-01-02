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
 * What it costs the GPU to load a CLUT. Each arm sends a list of small textured
 * rectangles through DMA channel 2, once with the CLUTs of the sequence and
 * once with every CLUT replaced by the first one, and times both with root
 * counter 2. The two lists have the same words except for the CLUT attribute,
 * so the difference is the cost of the loads. The 1x64 and 1x200 rectangles lie
 * outside the drawing area. They load their CLUT and take long enough that the
 * GPU, and not the DMA, sets the pace.
 *
 * Output: RESULT shape sequence copies loads base diff*100/copies (min med max)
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

#include "common/hardware/dma.h"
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
#define R32(a) (*(volatile uint32_t *)(a))
#define D2_MADR R32(0xbf8010a0)
#define D2_BCR R32(0xbf8010a4)
#define D2_CHCR R32(0xbf8010a8)
#define D_DPCR R32(0xbf8010f0)
#define T2_VALUE R32(0xbf801120)
#define T2_MODE R32(0xbf801124)
#define CLUT_Y 490
#define COPIES 400
#define MAX_STEPS 4
#define REPS 5

// Two letters a step: the depth (4, 8, or F for 15bpp), then the CLUT. A is at
// 0,490. B is the row below it, S is on the same row at x=256. H is A with
// bit 15 of the attribute set.
static const char *const s_seqs[] = {
    "FAFB", "4A4H", "4A4B", "4A4S", "8A8B", "8A8S", "8A4B", "8A4S", "8A8A4B4B", "8A4A8B4B",
};
#define N_SEQS (sizeof(s_seqs) / sizeof(s_seqs[0]))
static const struct { const char *name; int x; int w; int h; } s_shapes[] = {
    {"outside-1x1", 600, 1, 1}, {"outside-1x64", 600, 1, 64}, {"outside-1x200", 600, 1, 200}, {"inside-1x1", 0, 1, 1}, {"inside-8x8", 0, 8, 8}, {"inside-16x16", 0, 16, 16}, {"inside-64x64", 0, 64, 64},
};
#define N_SHAPES (sizeof(s_shapes) / sizeof(s_shapes[0]))
static int32_t s_diff[N_SHAPES][N_SEQS];
static uint32_t s_list[COPIES * MAX_STEPS * 6];
static int s_interruptsWereEnabled;

static uint32_t clutOf(char c) {
    switch (c) {
        case 'B': return (CLUT_Y + 1) << 6;
        case 'S': return (CLUT_Y << 6) | 16;
        case 'H': return (CLUT_Y << 6) | 0x8000;
    }
    return CLUT_Y << 6;
}

static uint32_t timeSequence(const char *seq, unsigned shape, int same) {
    uint32_t *p = s_list;
    for (int k = 0; k < COPIES; k++) {
        for (const char *q = seq; *q; q += 2) {
            uint32_t depth = q[0] == '4' ? 0 : q[0] == '8' ? 1 : 2;
            int last = k == COPIES - 1 && !q[2];
            p[0] = (5u << 24) | (last ? 0xffffff : ((uint32_t)(p + 6) & 0xffffff));
            p[1] = 0xe1000400 | (depth << 7) | (640 / 64);
            p[2] = 0x65808080;
            p[3] = gpuXY(s_shapes[shape].x, 0);
            p[4] = clutOf(same ? 'A' : q[1]) << 16;
            p[5] = gpuXY(s_shapes[shape].w, s_shapes[shape].h);
            p += 6;
        }
    }
    gpuWaitIdle();
    GPU_STATUS = 0x04000002;
    uint32_t acc = 0;
    uint32_t prev = T2_VALUE & 0xffff;
    D2_MADR = (uint32_t)s_list & 0xffffff;
    D2_BCR = 0;
    D2_CHCR = 0x01000401;
    while ((D2_CHCR & 0x01000000) || (GPU_STATUS & 0x04000000) == 0) {
        uint32_t t = T2_VALUE & 0xffff;
        acc += (t - prev) & 0xffff;
        prev = t;
    }
    acc += (T2_VALUE - prev) & 0xffff;
    GPU_STATUS = 0x04000001;
    gpuWaitIdle();
    return acc;
}

static void sortReps(int32_t *v) {
    for (int i = 1; i < REPS; i++) {
        int32_t x = v[i];
        int j = i - 1;
        for (; j >= 0 && v[j] > x; j--) v[j + 1] = v[j];
        v[j + 1] = x;
    }
}

static void runArm(unsigned shape, unsigned n) {
    int32_t d[REPS];
    uint32_t loads = 0;
    uint32_t base = 0;
    for (int r = 0; r < REPS; r++) {
        base = timeSequence(s_seqs[n], shape, 1);
        loads = timeSequence(s_seqs[n], shape, 0);
        d[r] = (int32_t)(loads - base);
    }
    sortReps(d);
    s_diff[shape][n] = d[REPS / 2] * 100 / COPIES;
    ramsyscall_printf("RESULT %s %s %d %u %u %d %d %d\n", s_shapes[shape].name, s_seqs[n], COPIES, loads, base,
                      d[0] * 100 / COPIES, s_diff[shape][n], d[REPS - 1] * 100 / COPIES);
}
)

CESTER_BEFORE_ALL(clutload,
    s_interruptsWereEnabled = enterCriticalSection();
    gpuBasicSetup();
    ramsyscall_printf("GPUSTAT %08x\n", GPU_STATUS);
    // Every texel and every CLUT entry is opaque. A transparent texel takes less
    // time, so what the CLUTs hold would show up in the difference.
    gpuUpload(640, 0, 64, 64, 0, 0x1111);
    gpuUpload(0, CLUT_Y, 512, 2, 0, 0x1234);
    GPU_DATA = 0xe4000000 | 255 | (255 << 10);
    // 320x240 15-bit NTSC, showing what is drawn.
    GPU_STATUS = 0x08000001;
    GPU_STATUS = 0x06c60260;
    GPU_STATUS = 0x07040010;
    GPU_STATUS = 0x03000000;
    D_DPCR = D_DPCR | 0x0800;
    T2_MODE = 0;
    for (unsigned s = 0; s < N_SHAPES; s++) {
        for (unsigned n = 0; n < N_SEQS; n++) runArm(s, n);
    }
)

CESTER_AFTER_ALL(clutload,
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(noTimeouts, clutload,
    cester_assert_uint_eq(0, g_gpuTimeouts);
)

// 15bpp uses no CLUT, and bit 15 of the attribute is not part of its position.
// Only the shapes outside the drawing area: on the v2 GPU the display slows
// drawing, which moves the others by a few cycles from run to run.
CESTER_TEST(noLoadCostsNothing, clutload,
    for (unsigned s = 0; s < 3; s++) {
        for (unsigned n = 0; n < 2; n++) {
            cester_assert_int_ge(s_diff[s][n], -100);
            cester_assert_int_le(s_diff[s][n], 100);
        }
    }
)

// In 1/100 cycles. 16 colors: 21 cycles on the v0 GPU, 25 on the v2 one. 256
// colors: 265 and 275. An 8bpp rectangle after a 4bpp one with another CLUT
// loads 16 colors, for the same cost.
CESTER_MAYBE_TEST(loadCosts, clutload,
    for (unsigned s = 1; s < 3; s++) {
        cester_assert_int_ge(s_diff[s][2], 2 * 1900);
        cester_assert_int_le(s_diff[s][2], 2 * 2800);
        cester_assert_int_ge(s_diff[s][4], 2 * 25500);
        cester_assert_int_le(s_diff[s][4], 2 * 28500);
        cester_assert_int_ge(s_diff[s][6], s_diff[s][2] - 300);
        cester_assert_int_le(s_diff[s][6], s_diff[s][2] + 300);
    }
)
