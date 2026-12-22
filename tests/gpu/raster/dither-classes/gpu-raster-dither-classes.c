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
 * The textured classes get command colour A0h. The modulated ones have texels
 * of 12, and 12 * A0h / 16 is 78h, so they give 15, or 14 with a negative
 * offset; the raw ones have texels of 16. A raw class drawn modulated would
 * give 20, a modulated one drawn raw 12. A0h is a multiple of 8 because the v0
 * GPU does not use the low three bits of the colour when it modulates a texel,
 * which the last case shows.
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
#define PAGE_MOD 9
#define PAGE_SWEEP 11
#define COL 0x808080
#define COL_TEX 0xa0a0a0

static char s_result[2][CLASSES];
static uint16_t s_px[64];
static uint8_t s_statBit9[2][CLASSES];
static int s_v0;
enum { SWEEP_RECT, SWEEP_TRI, SWEEP_GOURAUD, SWEEPS };
enum { TEXELS = 3 };
static const uint8_t s_texel[TEXELS] = {10, 16, 31};
// Of the 256 colours: results that fit all 8 bits of the colour, and the top 5.
static uint16_t s_fits8[SWEEPS][TEXELS];
static uint16_t s_fits5[SWEEPS][TEXELS];
static int s_interruptsWereEnabled;
static int s_timeoutIsSeen;

// Bit 28 of the command: gouraud; bit 27: quad; bit 26: textured; bit 24: raw.
static void poly(uint32_t cmd) {
    static const int16_t vx[4] = {0, 32, 0, 32};
    static const int16_t vy[4] = {0, 0, 32, 32};
    int n = (cmd & 0x08) ? 4 : 3;
    uint32_t col = (cmd & 0x04) ? COL_TEX : COL;
    uint32_t page = (cmd & 0x01) ? PAGE : PAGE_MOD;
    GPU_DATA = (cmd << 24) | col;
    for (int i = 0; i < n; i++) {
        if (i && (cmd & 0x10)) GPU_DATA = col;
        GPU_DATA = gpuXY(BX + vx[i], BY + vy[i]);
        if (cmd & 0x04) GPU_DATA = ((i == 1) ? ((0x100u | page) << 16) : 0) | (vy[i] << 8) | vx[i];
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
            GPU_DATA = (c == RECT_MOD ? 0x64000000 : 0x65000000) | COL_TEX;
            GPU_DATA = gpuXY(BX, BY);
            GPU_DATA = 0;
            GPU_DATA = gpuXY(8, 8);
            break;
        case RECT_MOD_8X8:
            GPU_DATA = 0x74000000 | COL_TEX;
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

// 'D': a pixel is one lower wherever the dither offset is negative; 'F': no dithering; '?': neither.
static char classify(int c) {
    int modulated =
        c == TRI_FLAT_MOD || c == TRI_GOURAUD_MOD || c == QUAD_FLAT_MOD || c == RECT_MOD || c == RECT_MOD_8X8;
    uint16_t flat = modulated ? 0x3def : 0x4210;
    unsigned d = 0;
    unsigned f = 0;
    for (int i = 0; i < 64; i++) {
        uint16_t v = s_bayer[(i >> 3) & 3][i & 3] < 0 ? flat - 0x0421 : flat;
        if (s_px[i] == v) d++;
        if (s_px[i] == flat) f++;
    }
    return d == 64 ? 'D' : f == 64 ? 'F' : '?';
}

static void run(int dither, int c) {
    ramsyscall_printf("RUN dither=%d %s\n", dither, s_names[c]);
    gpuUpload(BX, BY, 40, 40, 0, 0);
    // The page is 15bpp in the E1h too, for the rectangles.
    GPU_DATA = 0xe1000500 | (c == RECT_MOD || c == RECT_MOD_8X8 ? PAGE_MOD : PAGE) | (dither ? 0x200 : 0);
    draw(c);
    gpuWaitIdle();
    s_statBit9[dither][c] = (GPU_STATUS >> 9) & 1;
    gpuRead(BX, BY, 8, 8, s_px);
    s_result[dither][c] = classify(c);
    for (int y = 0; y < 4; y++) {
        ramsyscall_printf("  %04x %04x %04x %04x\n", s_px[y * 8], s_px[y * 8 + 1], s_px[y * 8 + 2], s_px[y * 8 + 3]);
    }
    ramsyscall_printf("RESULT dither=%d %s %c\n", dither, s_names[c], s_result[dither][c]);
}

static uint16_t modulate(unsigned texel, unsigned color) {
    unsigned v = (texel * color) >> 7;
    return (v > 31 ? 31 : v) * 0x0421;
}

// One small primitive per colour 00h..FFh, 2 pixels apart, without dithering.
static void sweep(int kind, int t) {
    static uint16_t px[512];
    uint32_t uv = t * 16 << 8;
    gpuUpload(0, BY, 512, 4, 0, 0x7c1f); /* no grey gives this */
    GPU_DATA = 0xe1000500 | PAGE_SWEEP;
    for (int c = 0; c < 256; c++) {
        uint32_t col = c * 0x010101;
        int x = c * 2;
        gpuWaitIdle();
        if (kind == SWEEP_RECT) {
            GPU_DATA = 0x64000000 | col;
            GPU_DATA = gpuXY(x, BY);
            GPU_DATA = uv;
            GPU_DATA = gpuXY(1, 1);
        } else {
            int g = kind == SWEEP_GOURAUD;
            GPU_DATA = (g ? 0x34000000 : 0x24000000) | col;
            GPU_DATA = gpuXY(x, BY);
            GPU_DATA = uv;
            if (g) GPU_DATA = col;
            GPU_DATA = gpuXY(x + 2, BY);
            GPU_DATA = ((0x100u | PAGE_SWEEP) << 16) | uv;
            if (g) GPU_DATA = col;
            GPU_DATA = gpuXY(x, BY + 2);
            GPU_DATA = uv;
        }
    }
    gpuRead(0, BY, 512, 1, px);
    for (int c = 0; c < 256; c++) {
        s_fits8[kind][t] += px[c * 2] == modulate(s_texel[t], c);
        s_fits5[kind][t] += px[c * 2] == modulate(s_texel[t], c & 0xf8);
    }
    ramsyscall_printf("SWEEP kind=%d texel=%d fits8=%d fits5=%d c8:%04x cc:%04x cd:%04x cf:%04x d0:%04x\n", kind,
                      s_texel[t], s_fits8[kind][t], s_fits5[kind][t], px[0xc8 * 2], px[0xcc * 2], px[0xcd * 2],
                      px[0xcf * 2], px[0xd0 * 2]);
}
)

CESTER_BEFORE_ALL(ditherclasses,
    s_interruptsWereEnabled = enterCriticalSection();
    GPU_STATUS = 0x00000000;
    s_v0 = (GPU_STATUS & 0x2000) == 0;
    ramsyscall_printf("GPU type bit 13: %d\n", !s_v0);
    gpuBasicSetup();
    s_timeoutIsSeen = gpuTimeoutIsSeen();
    gpuUpload(PAGE * 64, 0, 64, 64, 0, 0x4210);
    gpuUpload(PAGE_MOD * 64, 0, 64, 64, 0, 0x318c);
    for (int t = 0; t < TEXELS; t++) gpuUpload(PAGE_SWEEP * 64, t * 16, 16, 16, 0, s_texel[t] * 0x0421);
    for (int dither = 0; dither < 2; dither++) {
        for (int c = 0; c < CLASSES; c++) run(dither, c);
    }
    for (int k = 0; k < SWEEPS; k++) {
        for (int t = 0; t < TEXELS; t++) sweep(k, t);
    }
)

CESTER_AFTER_ALL(ditherclasses,
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

// Every wait ended, every read delivered its data, and a wait that cannot end
// is counted.
CESTER_TEST(noTimeouts, ditherclasses,
    cester_assert_int_eq(1, s_timeoutIsSeen);
    cester_assert_uint_eq(0, g_gpuTimeouts);
    cester_assert_uint_eq((2 * CLASSES + SWEEPS * TEXELS), g_gpuReads);
)

// GPUSTAT.9 after each draw: the dither bit was as asked for.
CESTER_TEST(ditherBitIsInGpustat, ditherclasses,
    for (unsigned d = 0; d < 2; d++) {
        for (int c = 0; c < CLASSES; c++) cester_assert_uint_eq(d, s_statBit9[d][c]);
    }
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

// Texel times command colour: the v2 GPU uses all 8 bits of the colour, the v0
// GPU the top 5. With texels of 16 the two give the same.
CESTER_TEST(modulationColorBits, ditherclasses,
    for (int k = 0; k < SWEEPS; k++) {
        for (int t = 0; t < TEXELS; t++) {
            cester_assert_uint_eq(256, (s_v0 ? s_fits5 : s_fits8)[k][t]);
            if (s_texel[t] != 16) cester_assert_uint_lt((s_v0 ? s_fits8 : s_fits5)[k][t], 256);
        }
    }
)
