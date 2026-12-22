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
 * Texture page bit 11 (Y + 512) on a console with 1 MB of VRAM. With GP1(09h)
 * bit 0 set, the v2 GPU reads its texels from VRAM that is not there and gets
 * all ones: color FFFFh at 15bpp, CLUT entry 255 at 8bpp and 15 at 4bpp. With
 * the bit clear, and on the v0 GPU, bit 11 changes nothing. Raw rectangles and
 * quads, the page set by GP0(E1h) and by the quad's own attribute.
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
#define OX 0
#define OY 300
#define W 8
#define BLUE 0x7c00
#define CLUTY 500
#define TEXU 4
#define TEXV 2

enum { GATE = 1, BIT11 = 2, ARMS = 4 };
static const uint8_t s_page[3] = {10, 11, 13};
static uint8_t s_lower[ARMS][3][2];    // pixels that are the texel of the lower page
static uint8_t s_ones[ARMS][3][2];     // pixels that are an all-ones texel
static uint8_t s_kept[ARMS][3][2];     // background pixels beside it
static uint8_t s_stat15[ARMS][3][2];
static uint16_t s_px[16 * W];
static uint16_t s_line[256];
static uint16_t s_upper[4];  // VRAM at Y=512 read back: gate 0, gate 1
static int s_v0;
static int s_interruptsWereEnabled;
static int s_timeoutIsSeen;

static uint16_t color(int depth, int u) { return depth == 2 ? 0x2000 | u : 0x4000 | u; }

static void textures(void) {
    for (int i = 0; i < 16; i++) s_line[i] = 0x3210 + (i & 3) * 0x4444;
    for (int y = 0; y < 16; y++) gpuUpload(640, y, 4, 1, s_line, 0);
    for (int i = 0; i < 8; i++) s_line[i] = (i * 2) | ((i * 2 + 1) << 8);
    for (int y = 0; y < 16; y++) gpuUpload(704, y, 8, 1, s_line, 0);
    for (int i = 0; i < 16; i++) s_line[i] = color(2, i);
    for (int y = 0; y < 16; y++) gpuUpload(832, y, 16, 1, s_line, 0);
    for (int i = 0; i < 256; i++) s_line[i] = 0x4000 | i;
    gpuUpload(0, CLUTY, 256, 1, s_line, 0);
}

static void run(int arm, int depth, int quad) {
    static const uint16_t ones[3] = {0x400f, 0x40ff, 0xffff};
    uint32_t page = (depth << 7) | s_page[depth] | ((arm & BIT11) ? 0x800 : 0);
    gpuWaitIdle();
    GPU_STATUS = 0x09000000;
    gpuUpload(OX, OY, 16, W, 0, BLUE);
    GPU_STATUS = 0x09000000 | (arm & GATE);
    GPU_DATA = 0x01000000;
    GPU_DATA = 0xe1000400 | (quad ? 0 : page);
    GPU_DATA = quad ? 0x2d808080 : 0x65808080;
    GPU_DATA = gpuXY(OX, OY);
    GPU_DATA = (CLUTY << 22) | (TEXV << 8) | TEXU;
    if (quad) {
        GPU_DATA = gpuXY(OX + W, OY);
        GPU_DATA = (page << 16) | (TEXV << 8) | (TEXU + W);
        GPU_DATA = gpuXY(OX, OY + W);
        GPU_DATA = ((TEXV + W) << 8) | TEXU;
        GPU_DATA = gpuXY(OX + W, OY + W);
        GPU_DATA = ((TEXV + W) << 8) | (TEXU + W);
    } else {
        GPU_DATA = gpuXY(W, W);
    }
    gpuWaitIdle();
    s_stat15[arm][depth][quad] = (GPU_STATUS >> 15) & 1;
    GPU_STATUS = 0x09000000;
    gpuRead(OX, OY, 16, W, s_px);
    for (int i = 0; i < 16 * W; i++) {
        int x = i & 15;
        if (x >= W) {
            s_kept[arm][depth][quad] += s_px[i] == BLUE;
        } else {
            s_lower[arm][depth][quad] += s_px[i] == color(depth, TEXU + x);
            s_ones[arm][depth][quad] += s_px[i] == ones[depth];
        }
    }
    ramsyscall_printf("RESULT gate=%d bit11=%d depth=%d quad=%d lower=%d ones=%d kept=%d stat15=%d first=%04x\n", arm & GATE,
                      arm >> 1, depth, quad, s_lower[arm][depth][quad], s_ones[arm][depth][quad],
                      s_kept[arm][depth][quad], s_stat15[arm][depth][quad], s_px[0]);
}
)

CESTER_BEFORE_ALL(openbus,
    s_interruptsWereEnabled = enterCriticalSection();
    GPU_STATUS = 0x00000000;
    s_v0 = (GPU_STATUS & 0x2000) == 0;
    gpuBasicSetup();
    GPU_STATUS = 0x09000000;
    s_timeoutIsSeen = gpuTimeoutIsSeen();
    textures();
    gpuRead(640, 512, 2, 1, &s_upper[0]);
    GPU_STATUS = 0x09000001;
    gpuRead(640, 512, 2, 1, &s_upper[2]);
    ramsyscall_printf("v0=%d Y=512 reads %04x, with GP1(09h)=1 %04x\n", s_v0, s_upper[0], s_upper[2]);
    for (int arm = 0; arm < ARMS; arm++)
        for (int depth = 0; depth < 3; depth++)
            for (int quad = 0; quad < 2; quad++) run(arm, depth, quad);
)

CESTER_AFTER_ALL(openbus,
    GPU_STATUS = 0x09000000;
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

// Every wait ended, every read delivered its data, and a wait that cannot end
// is counted.
CESTER_TEST(noTimeouts, openbus,
    cester_assert_int_eq(1, s_timeoutIsSeen);
    cester_assert_uint_eq(0, g_gpuTimeouts);
    cester_assert_uint_eq((ARMS * 3 * 2 + 2), g_gpuReads);
)

// Without bit 11, or with GP1(09h) bit 0 clear, the lower page is drawn.
CESTER_TEST(lowerPageIsDrawn, openbus,
    for (int arm = 0; arm < ARMS; arm++) {
        if (arm == (GATE | BIT11)) continue;
        for (int i = 0; i < 6; i++) {
            cester_assert_uint_eq(W * W, s_lower[arm][i >> 1][i & 1]);
            cester_assert_uint_eq(W * W, s_kept[arm][i >> 1][i & 1]);
        }
    }
)

// Transfers see the same: Y=512 is Y=0, or FFFFh with GP1(09h) bit 0 set on v2.
CESTER_MAYBE_TEST(upperHalfReadsAllOnes, openbus,
    cester_assert_uint_eq(0x3210, s_upper[0]);
    cester_assert_uint_eq(s_v0 ? 0x3210 : 0xffff, s_upper[2]);
)

// Both set: all-ones texels on v2, drawn like any others. No change on v0.
CESTER_MAYBE_TEST(missingPageIsAllOnes, openbus,
    for (int i = 0; i < 6; i++) {
        int arm = GATE | BIT11;
        cester_assert_uint_eq(s_v0 ? W * W : 0, s_lower[arm][i >> 1][i & 1]);
        cester_assert_uint_eq(s_v0 ? 0 : W * W, s_ones[arm][i >> 1][i & 1]);
        cester_assert_uint_eq(W * W, s_kept[arm][i >> 1][i & 1]);
        cester_assert_uint_eq(!s_v0, s_stat15[arm][i >> 1][i & 1]);
    }
)
