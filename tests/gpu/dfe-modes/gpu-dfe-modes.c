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
 * The row skip of GP0(E1h).10=0 outside the case dfe-480i covers.
 *
 * "Row" arms draw 512 rows of 2 pixels, one per scanline, and note GPUSTAT.31
 * around each one, in several video modes, inside and outside the display
 * area. "Tall" arms draw one primitive in 480i right after GPUSTAT.31 changes,
 * from an even and from an odd first row, and read all its rows back. Every row
 * is seeded with its own number, so a row is drawn (white), skipped (its seed)
 * or an error.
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
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
#define ROWS 512

struct Arm {
    const char *name;
    uint8_t mode;
    uint8_t dfe;
    int16_t dispX, dispY;
    int16_t x;
};

enum { CTL_480I, CTL_480I_DFE1, OUT_RIGHT, DISP_MOVED, NTSC_240P_320, NTSC_240P_256, NTSC_240I, NTSC_VRES_ONLY,
       PAL_240P, PAL_480I, PAL_240I, ARMS };

static const struct Arm s_arms[ARMS] = {
    {"ntsc-480i", 0x27, 0, 0, 0, 0},
    {"ntsc-480i-dfe1", 0x27, 1, 0, 0, 0},
    {"ntsc-480i-x700", 0x27, 0, 0, 0, 700},
    {"ntsc-480i-disp-y17", 0x27, 0, 0, 17, 0},
    {"ntsc-240p-320", 0x01, 0, 0, 0, 0},
    {"ntsc-240p-256", 0x00, 0, 0, 0, 0},
    {"ntsc-240-interlaced", 0x21, 0, 0, 0, 0},
    {"ntsc-bit2-only", 0x05, 0, 0, 0, 0},
    {"pal-240p", 0x09, 0, 0, 0, 0},
    {"pal-480i", 0x2f, 0, 0, 0, 0},
    {"pal-240-interlaced", 0x29, 0, 0, 0, 0},
};

// [bit 31][row parity][drawn], split at row 480 for the rows below the display.
static uint16_t s_rows[ARMS][2][2][2][2];
static uint16_t s_unsure[ARMS];
static uint16_t s_wrong[ARMS];     // neither white nor the seed
static uint32_t s_stat[ARMS];      // GPUSTAT after the last draw

enum { RECT, TRI, QUAD, GQUAD, TQUAD, VLINE, GVLINE, FILL, KINDS };
static const char *const s_kinds[KINDS] = {"rect", "tri", "quad", "gouraud-quad", "tex-quad", "vline",
                                           "shaded-vline", "fill"};
#define TALLROWS 440
// [kind][bit 31][first row]
static uint8_t s_tall[KINDS][2][2][TALLROWS + 2];
static uint8_t s_tallStable[KINDS][2][2];
#define WHITE 0x7fff
#define SEED(y) (0x2000 | (y))
static uint16_t s_px[ROWS * 2];
static uint8_t s_st[ROWS];
static int s_v0;
static int s_interruptsWereEnabled;
static int s_timeoutIsSeen;

static void setMode(uint8_t mode, int dx, int dy) {
    int pal = mode & 8;
    gpuBasicSetup();
    GPU_STATUS = 0x06000000 | 0x260 | (0xc60 << 12);
    GPU_STATUS = pal ? (0x07000000 | 0x023 | (0x123 << 10)) : (0x07000000 | 0x010 | (0x100 << 10));
    GPU_STATUS = 0x05000000 | dx | (dy << 10);
    GPU_STATUS = 0x08000000 | mode;
    GPU_STATUS = 0x03000000;
    COUNTERS[1].mode = 0x0100;
}

static void nextLine(void) {
    uint16_t l = COUNTERS[1].value;
    for (unsigned i = 0; i < 2000; i++) {
        if (COUNTERS[1].value != l) return;
    }
}

static void seedRows(int x) {
    for (int y = 0; y < ROWS; y++) s_px[y * 2] = s_px[y * 2 + 1] = SEED(y);
    gpuUpload(x, 0, 2, ROWS, s_px, 0);
}

static int waitBit31(unsigned v) {
    for (unsigned i = 0; i < 1000000; i++) {
        if ((GPU_STATUS >> 31) == v) return 1;
    }
    return 0;
}

static void rowArm(int a) {
    const struct Arm *arm = &s_arms[a];
    ramsyscall_printf("RUN rows %s\n", arm->name);
    setMode(arm->mode, arm->dispX, arm->dispY);
    seedRows(arm->x);
    // Three fields for the mode to settle.
    for (int i = 0; i < 800; i++) nextLine();
    GPU_DATA = 0xe1000000 | (arm->dfe ? 0x400 : 0);
    for (int y = 0; y < ROWS; y++) {
        nextLine();
        // Away from the hblank edge, where bit 31 changes in 240-line modes.
        for (volatile int i = 0; i < 20; i++);
        gpuWaitIdle();
        unsigned before = GPU_STATUS >> 31;
        GPU_DATA = 0x60ffffff;
        GPU_DATA = gpuXY(arm->x, y);
        GPU_DATA = gpuXY(2, 1);
        gpuWaitIdle();
        unsigned after = GPU_STATUS >> 31;
        s_st[y] = before == after ? before : 2;
    }
    s_stat[a] = GPU_STATUS;
    gpuRead(arm->x, 0, 2, ROWS, s_px);
    for (int y = 0; y < ROWS; y++) {
        if (s_st[y] == 2) {
            s_unsure[a]++;
            continue;
        }
        if (s_px[y * 2] != WHITE && s_px[y * 2] != SEED(y)) {
            s_wrong[a]++;
            continue;
        }
        s_rows[a][y >= 480][s_st[y]][y & 1][s_px[y * 2] == WHITE]++;
    }
    for (int lo = 0; lo < 2; lo++) {
        for (int b = 0; b < 2; b++) {
            ramsyscall_printf("ROWS %s rows%s bit31=%d even drawn=%d skipped=%d odd drawn=%d skipped=%d\n", arm->name,
                              lo ? "480+" : "0+", b, s_rows[a][lo][b][0][1], s_rows[a][lo][b][0][0],
                              s_rows[a][lo][b][1][1], s_rows[a][lo][b][1][0]);
        }
    }
    ramsyscall_printf("ROWS %s bit31 changed during the draw: %d wrong=%d gpustat=%08x\n", arm->name, s_unsure[a],
                      s_wrong[a], s_stat[a]);
}

static void tall(int kind, int y0, int h) {
    // Column x=0..15 is covered on every row by all of the areas.
    int y1 = y0 + h;
    switch (kind) {
        case RECT:
            GPU_DATA = 0x60ffffff;
            GPU_DATA = gpuXY(0, y0);
            GPU_DATA = gpuXY(16, h);
            break;
        case TRI:
            GPU_DATA = 0x20ffffff;
            GPU_DATA = gpuXY(0, y0);
            GPU_DATA = gpuXY(64, y0);
            GPU_DATA = gpuXY(0, y1);
            break;
        case QUAD:
            GPU_DATA = 0x28ffffff;
            GPU_DATA = gpuXY(0, y0);
            GPU_DATA = gpuXY(16, y0);
            GPU_DATA = gpuXY(0, y1);
            GPU_DATA = gpuXY(16, y1);
            break;
        case GQUAD:
            GPU_DATA = 0x38ffffff;
            GPU_DATA = gpuXY(0, y0);
            GPU_DATA = 0xffffff;
            GPU_DATA = gpuXY(16, y0);
            GPU_DATA = 0xffffff;
            GPU_DATA = gpuXY(0, y1);
            GPU_DATA = 0xffffff;
            GPU_DATA = gpuXY(16, y1);
            break;
        case TQUAD:
            // 15bpp page at x=960, one texel.
            GPU_DATA = 0x2d808080;
            GPU_DATA = gpuXY(0, y0);
            GPU_DATA = 0;
            GPU_DATA = gpuXY(16, y0);
            GPU_DATA = 0x010f0000;
            GPU_DATA = gpuXY(0, y1);
            GPU_DATA = 0;
            GPU_DATA = gpuXY(16, y1);
            GPU_DATA = 0;
            break;
        case VLINE:
            GPU_DATA = 0x40ffffff;
            GPU_DATA = gpuXY(0, y0);
            GPU_DATA = gpuXY(0, y1 - 1);
            break;
        case GVLINE:
            GPU_DATA = 0x50ffffff;
            GPU_DATA = gpuXY(0, y0);
            GPU_DATA = 0xffffff;
            GPU_DATA = gpuXY(0, y1 - 1);
            break;
        case FILL:
            GPU_DATA = 0x02ffffff;
            GPU_DATA = gpuXY(0, y0);
            GPU_DATA = gpuXY(16, h);
            break;
    }
}

static void tallArm(int kind, unsigned bit31, int y0) {
    ramsyscall_printf("RUN tall %s bit31=%d y0=%d\n", s_kinds[kind], bit31, y0);
    setMode(0x27, 0, 0);
    seedRows(0);
    gpuUpload(960, 0, 2, 1, 0, 0x7fff);
    for (int i = 0; i < 800; i++) nextLine();
    GPU_DATA = 0xe1000000;
    int ok = waitBit31(!bit31) && waitBit31(bit31);
    tall(kind, y0, TALLROWS);
    gpuWaitIdle();
    s_tallStable[kind][bit31][y0] = ok && ((GPU_STATUS >> 31) == bit31);
    gpuRead(0, 0, 2, ROWS, s_px);
    unsigned n[2] = {0, 0};
    char head[13];
    for (int y = 0; y < TALLROWS + 2; y++) {
        // 2 is neither, and fails tallErrors() whatever the row should be.
        uint8_t d = s_px[y * 2] == WHITE ? 1 : s_px[y * 2] == SEED(y) ? 0 : 2;
        s_tall[kind][bit31][y0][y] = d;
        n[y & 1] += d == 1;
        if (y < 12) head[y] = d == 2 ? '?' : d ? '#' : '.';
    }
    head[12] = 0;
    ramsyscall_printf("TALL %s bit31=%d y0=%d stable=%d rows 0-11 %s even=%d odd=%d\n", s_kinds[kind], bit31, y0,
                      s_tallStable[kind][bit31][y0], head, n[0], n[1]);
}

// Rows of a tall primitive that differ from "drawn unless parity == bit 31". With
// swapFirst, a first row of the skipped parity is drawn and the next one is not.
static unsigned tallErrors(int kind, int swapFirst) {
    unsigned e = 0;
    for (unsigned b = 0; b < 2; b++) {
        for (int y0 = 0; y0 < 2; y0++) {
            for (int y = 0; y < TALLROWS + 2; y++) {
                unsigned want = y >= y0 && y < y0 + TALLROWS && (unsigned)(y & 1) != b;
                if (swapFirst && (unsigned)y0 == b && (y == y0 || y == y0 + 1)) want = !want;
                if (s_tall[kind][b][y0][y] != want) e++;
            }
        }
    }
    return e;
}

// Rows whose parity equals GPUSTAT.31 (the ones 480i skips) or differs from it.
static unsigned rowsOf(int a, int lo, int sameParity, int drawn) {
    return s_rows[a][lo][0][!sameParity][drawn] + s_rows[a][lo][1][sameParity][drawn];
}

// GPUSTAT.17-22 (the mode) and GPUSTAT.10 (GP0(E1h).10) are as the case expects,
// which is written out in the case and not taken from s_arms, and all 512 rows
// are counted. A run of 512 lines meets at most two field changes, so no more than
// two rows can be left out for bit 31 having changed during the draw. In 240-line
// modes, where it changes every line, the draws keep away from the change.
static void assertArmRan(int a, uint32_t stat) {
    cester_assert_uint_eq(stat, (s_stat[a] & 0x007e0400));
    unsigned rows = s_unsure[a];
    for (int i = 0; i < 8; i++) rows += rowsOf(a, i & 1, (i >> 1) & 1, i >> 2);
    cester_assert_uint_eq(ROWS, rows);
    cester_assert_uint_le(s_unsure[a], 2);
    cester_assert_uint_eq(0, s_wrong[a]);
}

// Every row is drawn, and some of them are rows that 480i would skip.
static void assertNoSkip(int a, uint32_t stat) {
    assertArmRan(a, stat);
    for (int i = 0; i < 4; i++) cester_assert_uint_eq(0, rowsOf(a, i & 1, i >> 1, 0));
    cester_assert_uint_ne(0, rowsOf(a, 0, 1, 1));
}

// Every row of the parity in GPUSTAT.31 is skipped and every other one drawn,
// above and below row 480. Both values of the bit were met in rows 0 to 479.
static void assertSkip(int a, uint32_t stat) {
    assertArmRan(a, stat);
    for (int lo = 0; lo < 2; lo++) {
        cester_assert_uint_eq(0, rowsOf(a, lo, 1, 1));
        cester_assert_uint_eq(0, rowsOf(a, lo, 0, 0));
        cester_assert_uint_ne(0, rowsOf(a, lo, 1, 0));
        cester_assert_uint_ne(0, rowsOf(a, lo, 0, 1));
    }
    cester_assert_uint_ne(0, s_rows[a][0][0][0][0]);
    cester_assert_uint_ne(0, s_rows[a][0][1][1][0]);
}
)

CESTER_BEFORE_ALL(dfemodes,
    s_interruptsWereEnabled = enterCriticalSection();
    IMASK = 0;
    GPU_STATUS = 0x00000000;
    s_timeoutIsSeen = gpuTimeoutIsSeen();
    s_v0 = (GPU_STATUS & 0x2000) == 0;
    ramsyscall_printf("GPUSTAT after reset %08x v0=%d\n", GPU_STATUS, s_v0);
    for (int k = 0; k < KINDS; k++) {
        for (int i = 0; i < 4; i++) tallArm(k, i >> 1, i & 1);
    }
    for (int a = 0; a < ARMS; a++) rowArm(a);
)

CESTER_AFTER_ALL(dfemodes,
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

// Every wait ended, every read delivered its data, and a wait that cannot end
// is counted.
CESTER_TEST(noTimeouts, dfemodes,
    cester_assert_int_eq(1, s_timeoutIsSeen);
    cester_assert_uint_eq(0, g_gpuTimeouts);
    cester_assert_uint_eq((KINDS * 4 + ARMS), g_gpuReads);
)

// No row is skipped unless GP1(08h) bits 2 and 5 are both set.
CESTER_TEST(noSkipIn240Lines, dfemodes,
    assertNoSkip(NTSC_240P_320, 0x00020000);
    assertNoSkip(NTSC_240P_256, 0x00000000);
    assertNoSkip(NTSC_240I, 0x00420000);
    assertNoSkip(NTSC_VRES_ONLY, 0x000a0000);
    assertNoSkip(PAL_240P, 0x00120000);
    assertNoSkip(PAL_240I, 0x00520000);
)

// 480i skips the rows whose parity equals GPUSTAT.31, and the skip does not
// depend on where the target sits: X past the display, or the display area
// moved down in Y, give the same pattern. (The display start cannot be read back.)
CESTER_TEST(skip480iIsGlobal, dfemodes,
    int arms[3] = {CTL_480I, OUT_RIGHT, DISP_MOVED};
    for (int i = 0; i < 3; i++) assertSkip(arms[i], 0x004e0000);
    // With the bit set every row is drawn.
    assertNoSkip(CTL_480I_DFE1, 0x004e0400);
)

// PAL 480i skips rows the same way. Redux draws every row in PAL 480i, so
// this is settled on silicon.
CESTER_MAYBE_TEST(skip480iInPal, dfemodes,
    assertSkip(PAL_480I, 0x005e0000);
)

// GPUSTAT.31 kept its value from before each tall draw until after it.
CESTER_TEST(tallDrawsStayInOneField, dfemodes,
    for (int k = 0; k < KINDS; k++) {
        for (int i = 0; i < 4; i++) cester_assert_uint_eq(1, s_tallStable[k][i >> 1][i & 1]);
    }
)

// Polygons, textured/gouraud quads and lines follow the plain parity rule on
// both GPU versions - no first-row anomaly.
CESTER_TEST(noFirstRowQuirkForPolygonsAndLines, dfemodes,
    int kinds[7] = {RECT, TRI, QUAD, GQUAD, TQUAD, VLINE, GVLINE};
    for (int i = 0; i < 7; i++) cester_assert_uint_eq(0, tallErrors(kinds[i], 0));
)

// GP0(02h) fill: on the v2 GPU it follows the parity rule; on the v0 GPU, when
// the first row has the skipped parity that row is drawn anyway and the next
// row is skipped instead, then normal from the third row.
CESTER_TEST(fillFirstRowQuirkIsV0Only, dfemodes,
    cester_assert_uint_eq(0, tallErrors(FILL, s_v0));
)
