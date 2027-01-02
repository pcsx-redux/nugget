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
 * Semi-transparency of textured primitives, texel by texel, in 4, 8 and 15
 * bits per pixel. The texture repeats four texels: a colour with bit 15 set,
 * the same colour with bit 15 clear, 8000h and 0000h. With the command's
 * semi-transparency bit set only the texels with bit 15 are blended, whether
 * bit 15 comes from the CLUT or from a direct texel; 0000h is not drawn. The
 * command colour is 60h, so a modulated texel of 16 is 12 and a raw one 16.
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
#define BX 640
#define BY 64
#define BACK 0x2108
#define CLUT_Y 480

enum { RECT_RAW, RECT_MOD, TRI_RAW, QUAD_MOD, PRIMS };
static const char *const s_names[PRIMS] = {"rect-raw", "rect-mod", "tri-raw", "quad-mod"};
static const uint16_t s_colors[4] = {0xc210, 0x4210, 0x8000, 0x0000};
static const uint16_t s_modulated[4] = {0xb18c, 0x318c, 0x8000, 0x0000};
// Background 8, texel 16, 12 or 0, per blend mode: B/2+F/2, B+F, B-F, B+F/4.
static const uint16_t s_blendColor[4] = {0xb18c, 0xe318, 0x8000, 0xb18c};
static const uint16_t s_blendModulated[4] = {0xa94a, 0xd294, 0x8000, 0xad6b};
static const uint16_t s_blendBlack[4] = {0x9084, 0xa108, 0xa108, 0xa108};

static uint16_t s_px[64];
// [depth][primitive][blend mode][semi bit]: pixels that follow the rule.
static unsigned s_good[3][PRIMS][4][2];
static int s_interruptsWereEnabled;
static int s_timeoutIsSeen;

static void draw(int prim, uint32_t tp, int semi) {
    uint32_t clut = (CLUT_Y << 6) << 16;
    uint32_t s = semi ? 0x02000000 : 0;
    GPU_DATA = 0xe1000400 | tp;
    switch (prim) {
        case RECT_RAW:
        case RECT_MOD:
            GPU_DATA = (prim == RECT_RAW ? 0x65606060 : 0x64606060) | s;
            GPU_DATA = gpuXY(BX, BY);
            GPU_DATA = clut;
            GPU_DATA = gpuXY(8, 8);
            break;
        case TRI_RAW:
            GPU_DATA = 0x25606060 | s;
            GPU_DATA = gpuXY(BX, BY);
            GPU_DATA = clut;
            GPU_DATA = gpuXY(BX + 16, BY);
            GPU_DATA = (tp << 16) | 16;
            GPU_DATA = gpuXY(BX, BY + 16);
            GPU_DATA = 16 << 8;
            break;
        case QUAD_MOD:
            GPU_DATA = 0x2c606060 | s;
            GPU_DATA = gpuXY(BX, BY);
            GPU_DATA = clut;
            GPU_DATA = gpuXY(BX + 8, BY);
            GPU_DATA = (tp << 16) | 8;
            GPU_DATA = gpuXY(BX, BY + 8);
            GPU_DATA = 8 << 8;
            GPU_DATA = gpuXY(BX + 8, BY + 8);
            GPU_DATA = (8 << 8) | 8;
            break;
    }
}

static void run(int depth, int prim, int abr, int semi) {
    ramsyscall_printf("RUN %dbpp %s abr=%d semi=%d\n", depth == 2 ? 15 : 4 << depth, s_names[prim], abr, semi);
    gpuUpload(BX, BY, 16, 16, 0, BACK);
    GPU_DATA = 0x01000000;
    draw(prim, (depth << 7) | (abr << 5) | (8 + depth), semi);
    gpuRead(BX, BY, 8, 8, s_px);
    int modulated = prim == RECT_MOD || prim == QUAD_MOD;
    unsigned good = 0;
    for (int i = 0; i < 64; i++) {
        uint16_t want = (modulated ? s_modulated : s_colors)[i & 3];
        if ((i & 3) == 3) want = BACK;
        if (semi && (i & 3) == 0) want = (modulated ? s_blendModulated : s_blendColor)[abr];
        if (semi && (i & 3) == 2) want = s_blendBlack[abr];
        if (s_px[i] == want) good++;
    }
    s_good[depth][prim][abr][semi] = good;
    ramsyscall_printf("RESULT %dbpp %s abr=%d semi=%d c210:%04x 4210:%04x 8000:%04x 0000:%04x good=%d/64\n",
                      depth == 2 ? 15 : 4 << depth, s_names[prim], abr, semi, s_px[0], s_px[1], s_px[2], s_px[3], good);
}

#define ALL (64 * PRIMS * 4)

static unsigned good(int depth, int semi) {
    unsigned n = 0;
    for (int p = 0; p < PRIMS; p++) {
        for (int abr = 0; abr < 4; abr++) n += s_good[depth][p][abr][semi];
    }
    return n;
}
)

CESTER_BEFORE_ALL(semigate,
    s_interruptsWereEnabled = enterCriticalSection();
    gpuBasicSetup();
    s_timeoutIsSeen = gpuTimeoutIsSeen();
    for (int i = 0; i < 64; i++) s_px[i] = (i & 1) ? 0x0302 : 0x0100;
    for (int y = 0; y < 16; y++) gpuUpload(9 * 64, y, 64, 1, s_px, 0);
    for (int i = 0; i < 64; i++) s_px[i] = s_colors[i & 3];
    for (int y = 0; y < 16; y++) gpuUpload(10 * 64, y, 64, 1, s_px, 0);
    // The 4bpp texels are 0, 1, 2, 3 repeated.
    gpuUpload(8 * 64, 0, 64, 64, 0, 0x3210);
    gpuUpload(0, CLUT_Y, 256, 1, 0, 0x7fff);
    gpuUpload(0, CLUT_Y, 4, 1, s_colors, 0);
    for (int d = 0; d < 3; d++) {
        for (int p = 0; p < PRIMS; p++) {
            for (int abr = 0; abr < 4; abr++) {
                run(d, p, abr, 0);
                run(d, p, abr, 1);
            }
        }
    }
)

CESTER_AFTER_ALL(semigate,
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

// Every wait ended, every read delivered its data, and a wait that cannot end
// is counted.
CESTER_TEST(noTimeouts, semigate,
    cester_assert_int_eq(1, s_timeoutIsSeen);
    cester_assert_uint_eq(0, g_gpuTimeouts);
    cester_assert_uint_eq((3 * PRIMS * 4 * 2), g_gpuReads);
)

CESTER_TEST(commandBitClearBlendsNothing, semigate,
    for (int d = 0; d < 3; d++) cester_assert_uint_eq(ALL, good(d, 0));
)

CESTER_TEST(gate4bpp, semigate,
    cester_assert_uint_eq(ALL, good(0, 1));
)

CESTER_TEST(gate8bpp, semigate,
    cester_assert_uint_eq(ALL, good(1, 1));
)

CESTER_TEST(gate15bpp, semigate,
    cester_assert_uint_eq(ALL, good(2, 1));
)
