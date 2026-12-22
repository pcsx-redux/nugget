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
 * Which primitives GP0(E1h).9 dithers. Each class draws an 8x8 block whose
 * 8-bit colour is 80h in all three channels before the drop to 5 bits, so a
 * negative dither offset gives 15 and any other gives 16; without dithering
 * every pixel is 16. (84h would not do: 84h-4 to 84h+3 all give 16.)
 *
 * Gouraud and modulated polygons and all lines are dithered. Flat untextured
 * and raw-textured polygons are not, and no rectangle is, modulated or not.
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

#include "../../common/gpu-readback.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
enum {
    TRI_FLAT, TRI_GOURAUD, TRI_FLAT_MOD, TRI_GOURAUD_MOD, TRI_RAW, TRI_GOURAUD_RAW,
    QUAD_FLAT, QUAD_FLAT_MOD,
    LINE_MONO, LINE_SHADED, LINE_MONO_VERTICAL, POLYLINE_MONO,
    RECT_MONO, RECT_MOD, RECT_RAW, RECT_MOD_8X8,
    CLASSES
};

static const char *const s_names[CLASSES] = {
    "tri-flat", "tri-gouraud", "tri-flat-mod", "tri-gouraud-mod", "tri-raw", "tri-gouraud-raw",
    "quad-flat", "quad-flat-mod",
    "line-mono", "line-shaded", "line-mono-vert", "polyline-mono",
    "rect-mono", "rect-mod", "rect-raw", "rect-mod-8x8",
};

static const int8_t s_bayer[4][4] = {{-4, 0, -3, 1}, {2, -2, 3, -1}, {-3, 1, -4, 0}, {3, -1, 2, -2}};

#define BX 640
#define BY 64
#define PAGE 8
#define COL 0x808080

static char s_result[2][CLASSES];
static uint16_t s_px[64];
static int s_interruptsWereEnabled;

// Bit 28 of the command: gouraud; bit 27: quad; bit 26: textured; bit 24: raw.
static void poly(uint32_t cmd) {
    static const int16_t vx[4] = {0, 32, 0, 32};
    static const int16_t vy[4] = {0, 0, 32, 32};
    int n = (cmd & 0x08) ? 4 : 3;
    GPU_DATA = (cmd << 24) | COL;
    for (int i = 0; i < n; i++) {
        if (i && (cmd & 0x10)) GPU_DATA = COL;
        GPU_DATA = gpuXY(BX + vx[i], BY + vy[i]);
        if (cmd & 0x04) GPU_DATA = ((i == 1) ? ((0x100u | PAGE) << 16) : 0) | (vy[i] << 8) | vx[i];
    }
}

static void draw(int c) {
    switch (c) {
        case TRI_FLAT: poly(0x20); break;
        case TRI_GOURAUD: poly(0x30); break;
        case TRI_FLAT_MOD: poly(0x24); break;
        case TRI_GOURAUD_MOD: poly(0x34); break;
        case TRI_RAW: poly(0x25); break;
        case TRI_GOURAUD_RAW: poly(0x35); break;
        case QUAD_FLAT: poly(0x28); break;
        case QUAD_FLAT_MOD: poly(0x2c); break;
        case RECT_MONO:
            GPU_DATA = 0x60000000 | COL;
            GPU_DATA = gpuXY(BX, BY);
            GPU_DATA = gpuXY(8, 8);
            break;
        case RECT_MOD:
        case RECT_RAW:
            GPU_DATA = (c == RECT_MOD ? 0x64000000 : 0x65000000) | COL;
            GPU_DATA = gpuXY(BX, BY);
            GPU_DATA = 0;
            GPU_DATA = gpuXY(8, 8);
            break;
        case RECT_MOD_8X8:
            GPU_DATA = 0x74000000 | COL;
            GPU_DATA = gpuXY(BX, BY);
            GPU_DATA = 0;
            break;
        default:
            for (int i = 0; i < 8; i++) {
                gpuWaitIdle();
                switch (c) {
                    case LINE_MONO:
                        GPU_DATA = 0x40000000 | COL;
                        GPU_DATA = gpuXY(BX, BY + i);
                        GPU_DATA = gpuXY(BX + 7, BY + i);
                        break;
                    case LINE_SHADED:
                        GPU_DATA = 0x50000000 | COL;
                        GPU_DATA = gpuXY(BX, BY + i);
                        GPU_DATA = COL;
                        GPU_DATA = gpuXY(BX + 7, BY + i);
                        break;
                    case LINE_MONO_VERTICAL:
                        GPU_DATA = 0x40000000 | COL;
                        GPU_DATA = gpuXY(BX + i, BY);
                        GPU_DATA = gpuXY(BX + i, BY + 7);
                        break;
                    case POLYLINE_MONO:
                        GPU_DATA = 0x48000000 | COL;
                        GPU_DATA = gpuXY(BX, BY + i);
                        GPU_DATA = gpuXY(BX + 4, BY + i);
                        GPU_DATA = gpuXY(BX + 7, BY + i);
                        GPU_DATA = 0x55555555;
                        break;
                }
            }
            break;
    }
}

// 'D': the dither matrix on all 64 pixels; 'F': 16 everywhere; '?': neither.
static char classify(void) {
    unsigned d = 0;
    unsigned f = 0;
    for (int i = 0; i < 64; i++) {
        uint16_t v = s_bayer[(i >> 3) & 3][i & 3] < 0 ? 0x3def : 0x4210;
        if (s_px[i] == v) d++;
        if (s_px[i] == 0x4210) f++;
    }
    return d == 64 ? 'D' : f == 64 ? 'F' : '?';
}

static void run(int dither, int c) {
    ramsyscall_printf("RUN dither=%d %s\n", dither, s_names[c]);
    gpuUpload(BX, BY, 40, 40, 0, 0);
    // The page is 15bpp in the E1h too, for the rectangles.
    GPU_DATA = 0xe1000500 | PAGE | (dither ? 0x200 : 0);
    draw(c);
    gpuRead(BX, BY, 8, 8, s_px);
    s_result[dither][c] = classify();
    for (int y = 0; y < 4; y++) {
        ramsyscall_printf("  %04x %04x %04x %04x\n", s_px[y * 8], s_px[y * 8 + 1], s_px[y * 8 + 2], s_px[y * 8 + 3]);
    }
    ramsyscall_printf("RESULT dither=%d %s %c\n", dither, s_names[c], s_result[dither][c]);
}
)

CESTER_BEFORE_ALL(ditherclasses,
    s_interruptsWereEnabled = enterCriticalSection();
    gpuBasicSetup();
    gpuUpload(PAGE * 64, 0, 64, 64, 0, 0x4210);
    for (int dither = 0; dither < 2; dither++) {
        for (int c = 0; c < CLASSES; c++) run(dither, c);
    }
)

CESTER_AFTER_ALL(ditherclasses,
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(noTimeouts, ditherclasses,
    cester_assert_uint_eq(0, g_gpuTimeouts);
)

CESTER_TEST(bitClearDithersNothing, ditherclasses,
    for (int c = 0; c < CLASSES; c++) cester_assert_char_eq('F', s_result[0][c]);
)

CESTER_TEST(gouraudPolygonsAreDithered, ditherclasses,
    cester_assert_char_eq('D', s_result[1][TRI_GOURAUD]);
    cester_assert_char_eq('D', s_result[1][TRI_GOURAUD_MOD]);
)

// Redux does not dither these.
CESTER_MAYBE_TEST(flatModulatedPolygonsAreDithered, ditherclasses,
    cester_assert_char_eq('D', s_result[1][TRI_FLAT_MOD]);
    cester_assert_char_eq('D', s_result[1][QUAD_FLAT_MOD]);
)

CESTER_TEST(flatAndRawPolygonsAreNot, ditherclasses,
    cester_assert_char_eq('F', s_result[1][TRI_FLAT]);
    cester_assert_char_eq('F', s_result[1][TRI_RAW]);
    cester_assert_char_eq('F', s_result[1][QUAD_FLAT]);
)

// GP0(35h): the raw bit wins over the gouraud one. Redux dithers it.
CESTER_MAYBE_TEST(rawGouraudPolygonIsNot, ditherclasses,
    cester_assert_char_eq('F', s_result[1][TRI_GOURAUD_RAW]);
)

// Redux does not dither lines.
CESTER_MAYBE_TEST(linesAreDithered, ditherclasses,
    cester_assert_char_eq('D', s_result[1][LINE_MONO]);
    cester_assert_char_eq('D', s_result[1][LINE_SHADED]);
    cester_assert_char_eq('D', s_result[1][LINE_MONO_VERTICAL]);
    cester_assert_char_eq('D', s_result[1][POLYLINE_MONO]);
)

CESTER_TEST(rectanglesAreNot, ditherclasses,
    cester_assert_char_eq('F', s_result[1][RECT_MONO]);
    cester_assert_char_eq('F', s_result[1][RECT_MOD]);
    cester_assert_char_eq('F', s_result[1][RECT_RAW]);
    cester_assert_char_eq('F', s_result[1][RECT_MOD_8X8]);
)
