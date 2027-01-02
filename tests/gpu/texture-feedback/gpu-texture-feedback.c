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
 * A textured primitive that samples the area it draws to. Each source halfword
 * starts with its own number. After a raw draw with the destination N halfwords
 * further on, a pixel tells whether its texel was read before or after the same
 * primitive wrote there.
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
#define TEX_X 640
#define Y0 16
#define CLUT_Y 490
#define ROW 320
#define W 128
#define TWO_REPS 200

// What the source holds, and how a copy of it is told from the original.
// NUMBERS: 15bpp, every halfword has its own number. BLEND: 15bpp with bit 15
// set, blended as B+F, so each copy is one step brighter. IDX8 and IDX4: every
// texel is index 1, and the CLUT turns index K into a halfword full of K+1.
enum { NUMBERS, BLEND, IDX8, IDX4 };
enum { RECT, QUAD, TRI };
static const struct {
    const char *name;
    uint8_t source, shape, semi, check;
} s_arms[] = {
    {"rect-15bpp", NUMBERS, RECT, 0, 0},      {"rect-15bpp-check", NUMBERS, RECT, 0, 1},
    {"rect-15bpp-semi", NUMBERS, RECT, 1, 0}, {"rect-15bpp-blend", BLEND, RECT, 1, 0},
    {"quad-15bpp", NUMBERS, QUAD, 0, 0},      {"quad-15bpp-check", NUMBERS, QUAD, 0, 1},
    {"quad-15bpp-semi", NUMBERS, QUAD, 1, 0}, {"quad-15bpp-blend", BLEND, QUAD, 1, 0},
    {"tri-15bpp", NUMBERS, TRI, 0, 0},        {"tri-15bpp-blend", BLEND, TRI, 1, 0},
    {"rect-8bpp", IDX8, RECT, 0, 0},          {"rect-8bpp-semi", IDX8, RECT, 1, 0},
    {"rect-4bpp", IDX4, RECT, 0, 0},          {"rect-4bpp-semi", IDX4, RECT, 1, 0},
    {"quad-8bpp", IDX8, QUAD, 0, 0},          {"quad-4bpp", IDX4, QUAD, 0, 0},
};
#define N_ARMS (sizeof(s_arms) / sizeof(s_arms[0]))
static const int s_shifts[] = {0, 4, 8, 16, 24, 32, 40};
#define N_SHIFTS (sizeof(s_shifts) / sizeof(s_shifts[0]))
// The first pixel that shows a copy, W if none does. Now and then the v2 GPU
// writes a little later, so this is the earliest of SHIFT_REPS draws.
#define SHIFT_REPS 8
static uint8_t s_first[N_ARMS][N_SHIFTS];
static unsigned s_strange;
enum { NOTHING, CLEAR, PAGE, IDLE, BETWEENS };
static const char *const s_betweens[BETWEENS] = {"nothing", "GP0(01h)", "GP0(E1h)", "idle"};
static unsigned s_twoStale[BETWEENS];
static uint16_t s_seed[ROW];
static uint16_t s_out[ROW * 16];
static int s_isV2;
static int s_interruptsWereEnabled;

static void upload(int source) {
    for (int x = 0; x < ROW; x++) {
        s_seed[x] = source == NUMBERS ? x + 1 : source == BLEND ? 0x8421 : source == IDX8 ? 0x0101 : 0x1111;
    }
    gpuUpload(TEX_X, Y0, ROW, 1, s_seed, 0);
    if (source >= IDX8) {
        static uint16_t clut[256];
        uint16_t step = source == IDX8 ? 0x0101 : 0x1111;
        int last = source == IDX8 ? 255 : 15;
        for (int k = 0; k < 256; k++) clut[k] = k < last ? step * (k + 1) : 0xffff;
        gpuUpload(0, CLUT_Y, 256, 1, clut, 0);
    }
    GPU_DATA = 0x01000000;
    gpuWaitIdle();
}

static void draw(int shape, int semi, uint32_t page, int x, int w) {
    if (shape == RECT) {
        GPU_DATA = semi ? 0x67808080 : 0x65808080;
        GPU_DATA = gpuXY(x, Y0);
        GPU_DATA = ((CLUT_Y << 6) << 16) | (Y0 << 8);
        GPU_DATA = gpuXY(w, 1);
        return;
    }
    // One row high. The first triangle covers the row by itself.
    GPU_DATA = (shape == QUAD ? 0x2d808080 : 0x25808080) | (semi ? 0x02000000 : 0);
    GPU_DATA = gpuXY(x, Y0);
    GPU_DATA = ((CLUT_Y << 6) << 16) | (Y0 << 8);
    GPU_DATA = gpuXY(x + w, Y0);
    GPU_DATA = (page << 16) | (Y0 << 8) | w;
    GPU_DATA = gpuXY(x, Y0 + 1);
    GPU_DATA = Y0 << 8;
    if (shape == QUAD) {
        GPU_DATA = gpuXY(x + w, Y0 + 1);
        GPU_DATA = (Y0 << 8) | w;
    }
}

// Draws one row, W pixels wide, N halfwords to the right of its texels, over
// them. The digits are how many times the color of a pixel has been copied: 0
// was read before anything was written there.
static void shift(unsigned arm, unsigned ni, int rep) {
    char line[W + 1];
    int n = s_shifts[ni];
    int source = s_arms[arm].source;
    if (n == 0 && source < IDX8) return;
    uint32_t depth = source == IDX8 ? 1 : source == IDX4 ? 0 : 2;
    uint32_t page = (depth << 7) | (1 << 5) | (TEX_X / 64);
    upload(source);
    GPU_DATA = 0xe1000400 | page;
    if (s_arms[arm].check) GPU_DATA = 0xe6000002;
    draw(s_arms[arm].shape, s_arms[arm].semi, page, TEX_X + n, W);
    gpuWaitIdle();
    GPU_DATA = 0xe6000000;
    gpuRead(TEX_X, Y0, ROW, 1, s_out);
    int first = W;
    for (int i = 0; i < W; i++) {
        int px = s_out[n + i];
        int copies = -1;
        switch (source) {
            case NUMBERS:
                if ((i + 1 - px) % n == 0) copies = (i + 1 - px) / n;
                break;
            case BLEND:
                if ((px & 0x8000) && (px & 0x7fff) % 0x421 == 0) copies = (px & 0x7fff) / 0x421 - 2;
                break;
            case IDX8:
                if (px % 0x101 == 0) copies = px / 0x101 - 2;
                break;
            case IDX4:
                if (px % 0x1111 == 0) copies = px / 0x1111 - 2;
                break;
        }
        if (copies < 0) s_strange++;
        if (copies > 0 && first == W) first = i;
        line[i] = copies < 0 ? '?' : copies > 9 ? '+' : '0' + copies;
    }
    line[W] = 0;
    if (rep == 0 || first < s_first[arm][ni]) s_first[arm][ni] = first;
    if (rep == 0) ramsyscall_printf("SHIFT %s n=%d first=%d %s\n", s_arms[arm].name, n, first, line);
}

// A flat rectangle over the texels and a sprite that reads them, sent one after
// the other. Counts the texels that were read before the rectangle was written.
static void twoPrimitives(int w, int semi, int between) {
    unsigned runs = 0;
    unsigned texels = 0;
    int last = -1;
    for (int r = 0; r < TWO_REPS; r++) {
        gpuUpload(TEX_X, Y0, W, 1, 0, 0x0001);
        // So that a sprite that is never drawn shows.
        gpuUpload(TEX_X + W, Y0, W, 1, 0, 0x7c00);
        GPU_DATA = 0xe1000400 | (2 << 7) | (1 << 5) | (TEX_X / 64);
        GPU_DATA = 0x01000000;
        gpuWaitIdle();
        for (volatile int d = 0; d < (r & 7); d++) {
        }
        GPU_DATA = semi ? 0x6200f800 : 0x6000f800;
        GPU_DATA = gpuXY(TEX_X, Y0);
        GPU_DATA = gpuXY(w, 1);
        if (between == CLEAR) GPU_DATA = 0x01000000;
        if (between == PAGE) GPU_DATA = 0xe1000400 | (2 << 7) | (2 << 5) | (TEX_X / 64);
        if (between == IDLE) gpuWaitIdle();
        draw(RECT, 0, 0, TEX_X + W, w);
        gpuWaitIdle();
        gpuRead(TEX_X + W, Y0, w, 1, s_out);
        int stale = 0;
        for (int i = 0; i < w; i++) {
            if (s_out[i] == 0x0001) {
                stale++;
                if (i > last) last = i;
            } else if (s_out[i] != (semi ? 0x03e1 : 0x03e0)) {
                s_strange++;
            }
        }
        runs += stale != 0;
        texels += stale;
    }
    s_twoStale[between] += texels;
    ramsyscall_printf("TWO w=%d semi=%d %s: stale in %u of %d runs, %u texels, last at %d\n", w, semi, s_betweens[between], runs,
                      TWO_REPS, texels, last);
}

// The destination is one row below the texels, 16 rows. Prints which columns
// still show the original in row r=1..15, as a count per column.
static void shiftDown(int w, int semi) {
    char line[65];
    static uint16_t rows[64 * 18];
    for (int i = 0; i < 64 * 18; i++) rows[i] = i + 1;
    gpuUpload(TEX_X, Y0, 64, 18, rows, 0);
    GPU_DATA = 0xe1000400 | (2 << 7) | (1 << 5) | (TEX_X / 64);
    GPU_DATA = 0x01000000;
    GPU_DATA = semi ? 0x67808080 : 0x65808080;
    GPU_DATA = gpuXY(TEX_X, Y0 + 1);
    GPU_DATA = Y0 << 8;
    GPU_DATA = gpuXY(w, 16);
    gpuWaitIdle();
    static uint16_t out[64 * 18];
    gpuRead(TEX_X, Y0, 64, 18, out);
    for (int x = 0; x < w; x++) {
        int old = 0;
        for (int r = 1; r < 16; r++) old += out[(r + 1) * 64 + x] == r * 64 + x + 1;
        line[x] = old > 9 ? 'a' + old - 10 : '0' + old;
    }
    line[w] = 0;
    ramsyscall_printf("DOWN w=%d semi=%d old rows per column %s\n", w, semi, line);
}
)

CESTER_BEFORE_ALL(feedback,
    static const uint8_t w[] = {4, 8, 12, 16, 20, 24, 32, 36, 40, 48, 64};
    s_interruptsWereEnabled = enterCriticalSection();
    gpuBasicSetup();
    // After a reset, bit 13 reads 0 on the v0 GPU only.
    s_isV2 = (GPU_STATUS & 0x2000) != 0;
    ramsyscall_printf("GPUSTAT %08x v2=%d\n", GPU_STATUS, s_isV2);
    for (unsigned a = 0; a < N_ARMS; a++) {
        for (unsigned n = 0; n < N_SHIFTS; n++) {
            for (int r = 0; r < SHIFT_REPS; r++) shift(a, n, r);
        }
    }
    for (unsigned i = 0; i < sizeof(w); i++) {
        for (int semi = 0; semi < 2; semi++) {
            shiftDown(w[i], semi);
            for (int c = 0; c < BETWEENS; c++) twoPrimitives(w[i], semi, c);
        }
    }
)

CESTER_AFTER_ALL(feedback,
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(noTimeouts, feedback,
    cester_assert_uint_eq(0, g_gpuTimeouts);
    cester_assert_uint_eq(0, s_strange);
)

// A cache entry (4 texels at 15bpp, 8 at 8bpp, 16 at 4bpp) is read as a whole.
// On the v0 GPU it sees every pixel before it. The v2 GPU holds pixels back and
// writes 32 at a time, or 16 when it has to read VRAM for each pixel (semi-
// transparent commands and the mask check), and reads one entry ahead.
CESTER_MAYBE_TEST(whereTheFirstCopyShows, feedback,
    for (unsigned a = 0; a < N_ARMS; a++) {
        int source = s_arms[a].source;
        int entry = source == IDX8 ? 8 : source == IDX4 ? 16 : 4;
        int held = s_arms[a].semi || s_arms[a].check ? 16 : 32;
        if (source >= IDX8) {
            // Shift 0: the texels are written faster than they are read.
            cester_assert_int_eq((s_isV2 ? held + entry : entry), s_first[a][0]);
        } else {
            cester_assert_int_eq((s_isV2 ? W : 4), s_first[a][1]);
            cester_assert_int_eq((s_isV2 ? held + entry : 16), s_first[a][3]);
        }
    }
)

// On the v2 GPU a primitive can read its first texels before the last pixels of
// the one before it are in VRAM. That is a matter of timing, so only the cases
// where it never happens are checked.
CESTER_TEST(waitingForIdleIsEnough, feedback,
    cester_assert_uint_eq(0, s_twoStale[IDLE]);
    if (!s_isV2) {
        for (int i = 0; i < BETWEENS; i++) cester_assert_uint_eq(0, s_twoStale[i]);
    }
)
