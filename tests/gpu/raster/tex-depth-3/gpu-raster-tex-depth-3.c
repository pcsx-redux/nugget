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
 * Texture page colour setting 3, against settings 0 to 2, from GP0(E1h) for a
 * rectangle and from the polygon's own texpage for a triangle and a quad. The
 * page holds 16x16 different halfwords, some with bit 15 set and one 0000h, and
 * the 256 CLUT entries all differ, so each setting gives its own picture.
 */

#include <stdint.h>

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
#define PAGE 8
#define BX 640
#define BY 64
#define BACK 0x1234
#define CLUT_Y 480

enum { RECT, TRI, QUAD, PRIMS };
static const char *const s_names[PRIMS] = {"rect", "tri", "quad"};
static uint16_t s_tex[256];
static uint16_t s_px[256];
// Pixels equal to the halfword of the page (the background where it is 0000h).
static unsigned s_direct[PRIMS][4];
// Pixels equal to the CLUT entry that a 4-bit or an 8-bit texel selects.
static unsigned s_clut4[PRIMS][4];
static unsigned s_clut8[PRIMS][4];
static uint16_t s_clut[256];
static unsigned s_same23[PRIMS];
static uint16_t s_two[256];
static uint32_t s_stat[PRIMS][4];
static int s_interruptsWereEnabled;
static int s_timeoutIsSeen;

static void draw(int prim, unsigned depth) {
    uint32_t tp = 0x400 | (depth << 7) | PAGE;
    uint32_t clut = (CLUT_Y << 6) << 16;
    // The polygons start from a depth that draws another picture (0 for 2, 1 for 3
    // and back), so theirs has to come from the packet.
    GPU_DATA = 0xe1000000 | (prim == RECT ? tp : (tp ^ 0x100));
    switch (prim) {
        case RECT:
            GPU_DATA = 0x65808080;
            GPU_DATA = gpuXY(BX, BY);
            GPU_DATA = clut;
            GPU_DATA = gpuXY(16, 16);
            break;
        case TRI:
            GPU_DATA = 0x25808080;
            GPU_DATA = gpuXY(BX, BY);
            GPU_DATA = clut;
            GPU_DATA = gpuXY(BX + 32, BY);
            GPU_DATA = (tp << 16) | 32;
            GPU_DATA = gpuXY(BX, BY + 32);
            GPU_DATA = 32 << 8;
            break;
        case QUAD:
            GPU_DATA = 0x2d808080;
            GPU_DATA = gpuXY(BX, BY);
            GPU_DATA = clut;
            GPU_DATA = gpuXY(BX + 16, BY);
            GPU_DATA = (tp << 16) | 16;
            GPU_DATA = gpuXY(BX, BY + 16);
            GPU_DATA = 16 << 8;
            GPU_DATA = gpuXY(BX + 16, BY + 16);
            GPU_DATA = (16 << 8) | 16;
            break;
    }
}

static void run(int prim, unsigned depth) {
    ramsyscall_printf("RUN %s depth=%d\n", s_names[prim], depth);
    gpuUpload(BX, BY, 40, 40, 0, BACK);
    GPU_DATA = 0x01000000;
    draw(prim, depth);
    gpuWaitIdle();
    s_stat[prim][depth] = GPU_STATUS;
    gpuRead(BX, BY, 16, 16, s_px);
    unsigned n = 0;
    unsigned n4 = 0;
    unsigned n8 = 0;
    unsigned same = 0;
    for (int i = 0; i < 256; i++) {
        if (s_px[i] == (s_tex[i] ? s_tex[i] : BACK)) n++;
        int u = i & 15;
        int row = i & ~15;
        if (s_px[i] == s_clut[(s_tex[row + u / 4] >> ((u & 3) * 4)) & 15]) n4++;
        if (s_px[i] == s_clut[(s_tex[row + u / 2] >> ((u & 1) * 8)) & 255]) n8++;
        if (depth == 2) s_two[i] = s_px[i];
        if (s_px[i] == s_two[i]) same++;
    }
    s_direct[prim][depth] = n;
    s_clut4[prim][depth] = n4;
    s_clut8[prim][depth] = n8;
    if (depth == 3) s_same23[prim] = same;
    ramsyscall_printf("RESULT %s depth=%d direct=%d clut4=%d clut8=%d of 256 "
                      "gpustat.7-8=%d px %04x %04x %04x %04x %04x\n", s_names[prim],
                      depth, n, n4, n8, (s_stat[prim][depth] >> 7) & 3, s_px[0], s_px[1], s_px[2], s_px[3], s_px[17]);
}
)

CESTER_BEFORE_ALL(texdepth3,
    s_interruptsWereEnabled = enterCriticalSection();
    gpuBasicSetup();
    s_timeoutIsSeen = gpuTimeoutIsSeen();
    for (int i = 0; i < 256; i++) s_tex[i] = i * 0x0193 + ((i & 3) == 3 ? 0x8000 : 0);
    gpuUpload(PAGE * 64, 0, 64, 64, 0, 0x5555);
    gpuUpload(PAGE * 64, 0, 16, 16, s_tex, 0);
    for (int i = 0; i < 256; i++) s_clut[i] = 0x6000 | i;
    gpuUpload(0, CLUT_Y, 256, 1, s_clut, 0);
    for (int p = 0; p < PRIMS; p++) {
        for (int d = 0; d < 4; d++) run(p, d);
    }
)

CESTER_AFTER_ALL(texdepth3,
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

// Every wait ended, every read delivered its data, and a wait that cannot end
// is counted.
CESTER_TEST(noTimeouts, texdepth3,
    cester_assert_int_eq(1, s_timeoutIsSeen);
    cester_assert_uint_eq(0, g_gpuTimeouts);
    cester_assert_uint_eq((PRIMS * 4), g_gpuReads);
)

CESTER_TEST(settings0And1UseTheClut, texdepth3,
    for (int p = 0; p < PRIMS; p++) {
        cester_assert_uint_eq(256, s_clut4[p][0]);
        cester_assert_uint_eq(256, s_clut8[p][1]);
    }
)

CESTER_TEST(setting2IsDirect, texdepth3,
    for (int p = 0; p < PRIMS; p++) cester_assert_uint_eq(256, s_direct[p][2]);
)

CESTER_TEST(setting3IsDirectToo, texdepth3,
    for (int p = 0; p < PRIMS; p++) {
        cester_assert_uint_eq(256, s_direct[p][3]);
        cester_assert_uint_eq(256, s_same23[p]);
    }
)

CESTER_TEST(settingStaysInGpustat, texdepth3,
    for (unsigned d = 0; d < 4; d++) {
        for (int p = 0; p < PRIMS; p++) cester_assert_uint_eq(d, ((s_stat[p][d] >> 7) & 3));
    }
)
