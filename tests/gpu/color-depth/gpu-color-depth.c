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
 * GP1(08h).4 (24bit display) does not change what GP0 draws. The same shapes
 * are drawn with the bit clear and set, on and off the display area, with and
 * without dithering, and every pixel is compared.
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
#include "common/hardware/dma.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
static int s_interruptsWereEnabled;
static int s_v0;

#define S 32
static uint16_t s_px[S * S * 6];
static uint32_t s_hash[6][7];
static uint32_t s_statOf[6];
static uint16_t s_firstPx[6][6];

static void settle(void) {
    for (volatile int k = 0; k < 40000; k++);
}

// gpuBasicSetup without its GP1(00h), which would clear the mode.
static void drawState(void) {
    GPU_STATUS = 0x04000001;
    GPU_DATA = 0xe3000000;
    GPU_DATA = 0xe4000000 | 1023 | (511 << 10);
    GPU_DATA = 0xe5000000;
    GPU_DATA = 0xe2000000;
    GPU_DATA = 0xe6000000;
}

static uint32_t hash(const uint16_t *p, int n) {
    uint32_t h = 0x811c9dc5;
    for (int i = 0; i < n; i++) h = (h ^ p[i]) * 0x01000193;
    return h;
}

// Six 32x32 squares: gouraud quad, flat quad, half transparent rectangle over
// it, textured rectangle, gouraud line fan, fill.
static void draw(int k, uint32_t mode, int dither, int y) {
    ramsyscall_printf("RUN mode %02x dither %d y %d\n", mode, dither, y);
    GPU_STATUS = 0x00000000;
    GPU_STATUS = 0x08000000 | mode;
    GPU_STATUS = 0x03000000;
    drawState();
    uint16_t tex[16];
    for (int i = 0; i < 16; i++) tex[i] = 0x0421 * (i + 1);
    gpuUpload(640, 256, 16, 1, tex, 0);
    gpuUpload(0, y, S * 6, S, 0, 0x2108);
    GPU_DATA = 0xe1000400 | (dither << 9) | (2 << 7) | (1 << 4) | 10;
    GPU_DATA = 0x38102030; GPU_DATA = gpuXY(0, y);
    GPU_DATA = 0xe0c0a0;   GPU_DATA = gpuXY(S, y);
    GPU_DATA = 0x30ff10;   GPU_DATA = gpuXY(0, y + S);
    GPU_DATA = 0x9010f0;   GPU_DATA = gpuXY(S, y + S);
    gpuWaitIdle();
    GPU_DATA = 0x28123456; GPU_DATA = gpuXY(S, y); GPU_DATA = gpuXY(S * 2, y); GPU_DATA = gpuXY(S, y + S);
    GPU_DATA = gpuXY(S * 2, y + S);
    gpuWaitIdle();
    GPU_DATA = 0x62fedcba; GPU_DATA = gpuXY(S * 2, y); GPU_DATA = gpuXY(S, S);
    gpuWaitIdle();
    GPU_DATA = 0x64808080; GPU_DATA = gpuXY(S * 3, y); GPU_DATA = 0; GPU_DATA = gpuXY(16, 1);
    gpuWaitIdle();
    for (int i = 0; i < S; i += 4) {
        GPU_DATA = 0x50102030; GPU_DATA = gpuXY(S * 4, y); GPU_DATA = 0xf0e0d0; GPU_DATA = gpuXY(S * 5 - 1, y + i);
        gpuWaitIdle();
    }
    GPU_DATA = 0x02563412; GPU_DATA = gpuXY(S * 5, y); GPU_DATA = gpuXY(S, S);
    gpuWaitIdle();
    s_statOf[k] = GPU_STATUS;
    gpuRead(0, y, S * 6, S, s_px);
    s_hash[k][6] = hash(s_px, S * S * 6);
    for (int q = 0; q < 6; q++) {
        uint32_t h = 0;
        for (int r = 0; r < S; r++) h = h * 31 + hash(s_px + r * S * 6 + q * S, S);
        s_hash[k][q] = h;
        s_firstPx[k][q] = s_px[q * S];
    }
    ramsyscall_printf("DEPTH mode=%02x dither=%d stat=%08x %08x %08x %08x %08x %08x %08x all %08x first %04x %04x %04x %04x %04x %04x\n",
                      mode, dither, s_statOf[k], s_hash[k][0], s_hash[k][1], s_hash[k][2], s_hash[k][3], s_hash[k][4],
                      s_hash[k][5], s_hash[k][6], s_px[0], s_px[S], s_px[S * 2], s_px[S * 3], s_px[S * 4], s_px[S * 5]);
}
)

CESTER_BEFORE_ALL(colordepth,
    s_interruptsWereEnabled = enterCriticalSection();
    IMASK = 0;
    GPU_STATUS = 0x00000000;
    for (volatile int k = 0; k < 40000; k++);
    s_v0 = (GPU_STATUS & 0x2000) == 0;
    ramsyscall_printf("GPUSTAT %08x v0=%d\n", GPU_STATUS, s_v0);

    draw(0, 0x01, 1, 0);
    draw(1, 0x11, 1, 0);
    draw(2, 0x01, 0, 0);
    draw(3, 0x11, 0, 0);
    draw(4, 0x01, 1, 320);
    draw(5, 0x11, 1, 320);
)

CESTER_AFTER_ALL(colordepth,
    GPU_STATUS = 0x00000000;
    GPU_STATUS = 0x09000000;
    GPU_STATUS = 0x08000000;
    GPU_STATUS = 0x03000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(noTimeouts, colordepth,
    cester_assert_uint_eq(0, g_gpuTimeouts);
    cester_assert_uint_eq(6, g_gpuReads);
)

CESTER_TEST(modeAndDitherAreSet, colordepth,
    for (int k = 0; k < 6; k++) {
        cester_assert_uint_eq((k & 1), ((s_statOf[k] >> 21) & 1));
        cester_assert_uint_eq((k == 2 || k == 3 ? 0 : 1), ((s_statOf[k] >> 9) & 1));
        cester_assert_uint_eq(0, (s_statOf[k] & 0x00800000));
    }
)

CESTER_TEST(everySquareIsDrawn, colordepth,
    for (int k = 0; k < 6; k++) {
        cester_assert_uint_eq((k == 2 || k == 3 ? 0x0886 : 0x0465), s_firstPx[k][0]);
        cester_assert_uint_eq(0x08ca, s_firstPx[k][1]);
        cester_assert_uint_eq(0x4e2f, s_firstPx[k][2]);
        cester_assert_uint_eq(0x0421, s_firstPx[k][3]);
        cester_assert_uint_eq(0x28c2, s_firstPx[k][5]);
    }
)

CESTER_MAYBE_TEST(linesAreDrawnAndDithered, colordepth,
    for (int k = 0; k < 6; k++) cester_assert_uint_eq((k == 2 || k == 3 ? 0x0886 : 0x0465), s_firstPx[k][4]);
    cester_assert_int_eq(1, (s_hash[0][4] != s_hash[2][4]));
)

// All 6144 pixels are the same with the bit clear and set.
CESTER_TEST(depthBitChangesNoPixel, colordepth,
    for (int k = 0; k < 6; k += 2) {
        for (int q = 0; q < 7; q++) cester_assert_uint_eq(s_hash[k][q], s_hash[k + 1][q]);
    }
)

// The comparison sees one bit of colour: dithering changes the gouraud quad.
// The lines have their own case above.
CESTER_TEST(ditherChangesTheGouraudQuad, colordepth,
    for (int q = 0; q < 6; q++) {
        if (q != 4) cester_assert_int_eq((q == 0), (s_hash[0][q] != s_hash[2][q]));
    }
)
