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
 * Drawing areas one pixel wide, one pixel high, a single pixel, and with the
 * right edge left of the left one or the bottom edge above the top one. The
 * edges of GP0(E3h) and GP0(E4h) are inclusive, so an area that starts and
 * ends in the same column still has that column.
 */

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "common/hardware/dma.h"
#include "common/hardware/gpu.h"
#include "common/hardware/hwregs.h"
#include "common/hardware/irq.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

#include "raster-helpers.h"

CESTER_BODY(
    // All of them cover or cross the pixel at 40, 25.
    static void drawPrimitive(int primitive) {
        switch (primitive) {
            case 0: rasterFlatRect(RASTER_CMD_RED, 30, 15, 21, 21); break;
            case 1: rasterFlatTri(RASTER_CMD_RED, 30, 15, 70, 15, 30, 55); break;
            case 2: rasterGouraudTri(RASTER_CMD_RED, 30, 15, RASTER_CMD_GREEN, 70, 15, RASTER_CMD_BLUE, 30, 55); break;
            case 3: rasterFlatQuad(RASTER_CMD_RED, 30, 15, 51, 15, 30, 36, 51, 36); break;
            case 4: rasterFlatLine(RASTER_CMD_RED, 30, 25, 50, 25); break;
            case 5: rasterFlatLine(RASTER_CMD_RED, 40, 15, 40, 35); break;
            case 6: rasterFlatLine(RASTER_CMD_RED, 30, 15, 50, 35); break;
        }
    }

    // How many pixels each primitive draws in the area. Pixels outside of the
    // area count as 1000.
    static int count(int primitive, int x1, int y1, int x2, int y2) {
        uint16_t strip[64];
        rasterReset();
        rasterClearTestRegion(16, 8, 64, 56);
        // setDrawingArea takes the end past the last pixel.
        setDrawingArea(x1, y1, x2 + 1, y2 + 1);
        drawPrimitive(primitive);
        rasterFlushPrimitive();
        int pixels = 0;
        for (int y = 8; y < 64; y++) {
            rasterReadStrip(16, y, 64, strip);
            for (int i = 0; i < 64; i++) {
                if (strip[i] == RASTER_SENTINEL) continue;
                int x = 16 + i;
                pixels += (x >= x1 && x <= x2 && y >= y1 && y <= y2) ? 1 : 1000;
            }
        }
        return pixels;
    }

    static void check(const char *name, int x1, int y1, int x2, int y2, const int *expected) {
        int got[7];
        for (int i = 0; i < 7; i++) got[i] = count(i, x1, y1, x2, y2);
        ramsyscall_printf("%s: rectangle %d, triangle %d, gouraud triangle %d, quad %d, lines %d %d %d\n", name, got[0], got[1], got[2], got[3], got[4], got[5], got[6]);
        for (int i = 0; i < 7; i++) cester_assert_int_eq(expected[i], got[i]);
    }
)

CESTER_TEST(twoColumns, narrowArea,
    static const int expected[7] = {22, 22, 22, 22, 2, 11, 2};
    check("two columns", 40, 20, 41, 30, expected);
)

CESTER_TEST(twoRows, narrowArea,
    static const int expected[7] = {42, 42, 42, 42, 21, 2, 2};
    check("two rows", 30, 25, 50, 26, expected);
)

CESTER_MAYBE_TEST(oneColumn, narrowArea,
    static const int expected[7] = {11, 11, 11, 11, 1, 11, 1};
    check("one column", 40, 20, 40, 30, expected);
)

CESTER_MAYBE_TEST(oneRow, narrowArea,
    static const int expected[7] = {21, 21, 21, 21, 21, 1, 1};
    check("one row", 30, 25, 50, 25, expected);
)

CESTER_MAYBE_TEST(onePixel, narrowArea,
    static const int expected[7] = {1, 1, 1, 1, 1, 1, 1};
    check("one pixel", 40, 25, 40, 25, expected);
)

CESTER_TEST(rightEdgeBeforeLeft, narrowArea,
    static const int expected[7] = {0, 0, 0, 0, 0, 0, 0};
    check("right edge before left", 41, 20, 40, 30, expected);
)

CESTER_TEST(bottomEdgeAboveTop, narrowArea,
    static const int expected[7] = {0, 0, 0, 0, 0, 0, 0};
    check("bottom edge above top", 30, 26, 50, 25, expected);
)
