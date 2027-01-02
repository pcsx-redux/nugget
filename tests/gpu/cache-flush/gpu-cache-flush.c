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
 * What makes the GPU see texels or CLUT entries that were changed in VRAM
 * after a draw had loaded them. Each case draws an 8x8 sprite, changes its
 * texels (or its CLUT) by one of four routes, sends one command that may flush,
 * draws the same sprite elsewhere, and only then reads both back. The second
 * sprite is stale (old colour) or fresh (new colour). The changed area and the
 * target of the command in between are read back too, after both draws, because
 * a change that never reached VRAM would look like a stale cache.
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
#define OLD 0x1234
#define NEW 0x5678
#define FAR_SEED 0x2468
#define TEX_X 640
#define CLUT_PAGE_X 512
#define CLUT_Y 490
#define SRC_X 800
#define SRC_Y 300
#define FAR_X 0
#define FAR_Y 200
#define OUT_X 300
#define OUT_Y 400

enum { TEXELS, CLUT, KINDS };
enum { BY_UPLOAD, BY_FILL, BY_COPY, BY_RECT, ROUTES };
enum { NOTHING, GP0_01, GP1_01, GP1_01_CUT, GP1_00, ATTRIBUTES, FAR_UPLOAD, FAR_FILL, FAR_COPY, FAR_READ, FAR_RECT, AFTERS };
static const char *const s_kinds[KINDS] = {"texels", "clut"};
static const char *const s_routes[ROUTES] = {"A0h-upload", "02h-fill", "80h-copy", "60h-rect"};
static const char *const s_afters[AFTERS] = {"nothing", "GP0(01h)", "GP1(01h)", "cut-GP1(01h)", "GP1(00h)", "E1h-E6h",
                                             "far-A0h",
                                             "far-02h", "far-80h", "far-C0h", "far-60h"};

// 'S' stale, 'F' fresh, '?' neither.
static char s_second[KINDS][ROUTES][AFTERS];
static unsigned s_goodFirst;
// Runs where the change is in VRAM, and where the command in between did its work.
static unsigned s_changeLanded;
static unsigned s_afterLanded[AFTERS];
static int s_interruptsWereEnabled;
static int s_timeoutIsSeen;

static uint32_t rgb24(uint16_t c) { return ((c & 0x1f) << 3) | ((c & 0x3e0) << 6) | ((c & 0x7c00) << 9); }

static void sprite(int kind, int x) {
    GPU_DATA = 0xe1000400 | (kind == TEXELS ? ((2 << 7) | (TEX_X / 64)) : (CLUT_PAGE_X / 64));
    GPU_DATA = 0x65808080;
    GPU_DATA = gpuXY(x, OUT_Y);
    GPU_DATA = (CLUT_Y << 6) << 16;
    GPU_DATA = gpuXY(8, 8);
    gpuWaitIdle();
}

static void change(int route, int x, int y, int h) {
    switch (route) {
        case BY_UPLOAD:
            gpuUpload(x, y, 16, h, 0, NEW);
            break;
        case BY_FILL:
        case BY_RECT:
            GPU_DATA = (route == BY_FILL ? 0x02000000 : 0x60000000) | rgb24(NEW);
            GPU_DATA = gpuXY(x, y);
            GPU_DATA = gpuXY(16, h);
            break;
        case BY_COPY:
            GPU_DATA = 0x80000000;
            GPU_DATA = gpuXY(SRC_X, SRC_Y);
            GPU_DATA = gpuXY(x, y);
            GPU_DATA = gpuXY(16, h);
            break;
    }
    gpuWaitIdle();
}

static void after(int what, uint16_t *px) {
    switch (what) {
        case GP0_01:
            GPU_DATA = 0x01000000;
            break;
        case GP1_01:
            GPU_STATUS = 0x01000000;
            break;
        case GP1_01_CUT:
            // FAR_RECT without its size word. The reset drops it, and the size
            // word is then a GP0(00h), so nothing is drawn.
            GPU_DATA = 0x60000000 | rgb24(NEW);
            GPU_DATA = gpuXY(FAR_X, FAR_Y);
            GPU_STATUS = 0x01000000;
            GPU_DATA = gpuXY(16, 2);
            break;
        case GP1_00:
            gpuBasicSetup();
            break;
        case ATTRIBUTES:
            // What gpuBasicSetup() sends, without the reset.
            GPU_DATA = 0xe3000000;
            GPU_DATA = 0xe4000000 | 1023 | (511 << 10);
            GPU_DATA = 0xe5000000;
            GPU_DATA = 0xe2000000;
            GPU_DATA = 0xe6000000;
            GPU_DATA = 0xe1000400;
            break;
        case FAR_RECT:
            change(BY_RECT, FAR_X, FAR_Y, 2);
            break;
        case FAR_UPLOAD:
            change(BY_UPLOAD, FAR_X, FAR_Y, 2);
            break;
        case FAR_FILL:
            change(BY_FILL, FAR_X, FAR_Y, 2);
            break;
        case FAR_COPY:
            change(BY_COPY, FAR_X, FAR_Y, 2);
            break;
        case FAR_READ:
            gpuRead(FAR_X, FAR_Y, 16, 2, px);
            break;
    }
    gpuWaitIdle();
}

static void run(int kind, int route, int what) {
    int x = kind == TEXELS ? TEX_X : 0;
    int y = kind == TEXELS ? 0 : CLUT_Y;
    int h = kind == TEXELS ? 16 : 1;
    uint16_t first[64];
    uint16_t second[64];
    uint16_t read[32];
    uint16_t far[32];
    static uint16_t changed[256];
    for (int i = 0; i < 32; i++) read[i] = 0;
    gpuUpload(FAR_X, FAR_Y, 16, 2, 0, FAR_SEED);
    gpuUpload(x, y, 16, h, 0, OLD);
    gpuUpload(SRC_X, SRC_Y, 16, 16, 0, NEW);
    gpuUpload(OUT_X, OUT_Y, 32, 8, 0, 0);
    GPU_DATA = 0x01000000;
    gpuWaitIdle();
    sprite(kind, OUT_X);
    change(route, x, y, h);
    after(what, read);
    sprite(kind, OUT_X + 16);
    gpuRead(OUT_X, OUT_Y, 8, 8, first);
    gpuRead(OUT_X + 16, OUT_Y, 8, 8, second);
    gpuRead(x, y, 16, h, changed);
    gpuRead(FAR_X, FAR_Y, 16, 2, far);
    unsigned stale = 0;
    unsigned fresh = 0;
    for (int i = 0; i < 64; i++) {
        if (first[i] == OLD) s_goodFirst++;
        if (second[i] == OLD) stale++;
        if (second[i] == NEW) fresh++;
    }
    int landed = 0;
    for (int i = 0; i < 16 * h; i++) landed += changed[i] == NEW;
    int farWritten = what == FAR_UPLOAD || what == FAR_FILL || what == FAR_COPY || what == FAR_RECT;
    int farGood = 0;
    for (int i = 0; i < 32; i++) {
        farGood += far[i] == (farWritten ? NEW : FAR_SEED) && read[i] == (what == FAR_READ ? FAR_SEED : 0);
    }
    if (landed == 16 * h) s_changeLanded++;
    if (farGood == 32) s_afterLanded[what]++;
    s_second[kind][route][what] = stale == 64 ? 'S' : fresh == 64 ? 'F' : '?';
    ramsyscall_printf("RESULT %s by %s then %s: "
                      "first=%04x second=%04x stale=%d fresh=%d changed=%d far=%04x ok=%d\n", s_kinds[kind],
                      s_routes[route], s_afters[what], first[0], second[0], stale, fresh,
                      landed, far[0], farGood);
}

// The CLUT cache: which entries a draw takes from the cache after the CLUT was
// changed in VRAM. A program is a list of steps, two letters each: what to draw
// and with which CLUT. '!' uploads new colours over all CLUTs. The last step
// draws every index once, and each of its pixels is the old or the new colour.
#define RAMP_X 576
#define RAMP2_X 704
#define SCRATCH_X 340
static const struct {
    const char *steps;
    uint16_t stale;  // pixels of the last draw that come from the cache
} s_programs[] = {
    // The same CLUT again, at the same depth.
    {"8A!8A", 256},
    {"4A!4A", 16},
    {"8A!qA", 256},
    {"8A!rA", 256},
    {"sA!8A", 256},
    {"8A!8H", 256},
    {"4A!4H", 16},
    // After GP0(01h).
    {"8A!c.8A", 0},
    {"4A!c.4A", 0},
    // The other depth. 8bpp loads 256 entries after 4bpp, 4bpp uses the first 16 of the 256.
    {"4A!8A", 0},
    {"4A!qA", 0},
    {"4A!8A4A", 0},
    {"8A!4A", 16},
    {"8A!pA", 16},
    {"8A!4A8A", 256},
    // Another CLUT in between or before.
    {"8A!8B8A", 0},
    {"8A8B!8A", 0},
    {"4A!4B4A", 0},
    {"8A!4B4A", 0},
    {"8A!8C", 0},
    {"4A!4C", 0},
    {"8A!4C", 0},
    {"8A!xB8A", 0},
    // A 4bpp draw with another CLUT replaces entries 0 to 15 only, and 8bpp then loads only those again.
    {"8A!4B8A", 240},
    {"8A4B!8A", 240},
    {"8A!4C8A", 240},
    {"8B4A!8A", 0},
    // Draws that use no CLUT.
    {"8A!FB8A", 256},
    {"8A!FA8A", 256},
    {"8A!u.8A", 256},
};
#define N_PROGRAMS (sizeof(s_programs) / sizeof(s_programs[0]))
static uint16_t s_clutStale[N_PROGRAMS];
static uint16_t s_clutFresh[N_PROGRAMS];
static uint16_t s_clutPixels[N_PROGRAMS];

static uint16_t clutColour(int fresh, int bank, int i) {
    return (fresh ? 0x4000 : 0) | (bank ? 0x2000 : 0) | (i + 1);
}

static void uploadCluts(int fresh) {
    static uint16_t row[512];
    for (int bank = 0; bank < 2; bank++) {
        for (int i = 0; i < 512; i++) row[i] = clutColour(fresh, bank, i);
        gpuUpload(0, CLUT_Y + bank, 512, 1, row, 0);
    }
}

static void uploadRamps(void) {
    static uint16_t t[8 * 16];
    for (int page = 0; page < 2; page++) {
        int x = page ? RAMP2_X : RAMP_X;
        for (int i = 0; i < 128; i++) t[i] = (i * 2) | ((i * 2 + 1) << 8);
        gpuUpload(x, 0, 8, 16, t, 0);
        for (int i = 0; i < 4; i++) t[i] = 0x3210 + i * 0x4444;
        gpuUpload(x, 32, 4, 1, t, 0);
    }
}

// 8 and 4: a 16x16 or 16x1 rectangle with every index at that depth. r: as 8,
// from another texture page. s: 8bpp, indexes 0 to 15 only. q and p: quads at
// 8bpp and 4bpp. F: 15bpp. u: untextured. x: 8bpp, outside the drawing area.
// c: GP0(01h). CLUT C is 16 pixels right of A, H is A with bit 15 set.
static int step(char what, char clut, int x) {
    uint32_t c = clut == 'B' ? (CLUT_Y + 1) << 6 : clut == 'C' ? (CLUT_Y << 6) | 1
                 : clut == 'H' ? (CLUT_Y << 6) | 0x8000 : CLUT_Y << 6;
    int four = what == '4' || what == 'p';
    int h = four || what == 's' ? 1 : 16;
    uint32_t page = (what == 'r' ? RAMP2_X : RAMP_X) / 64 | (four ? 0 : what == 'F' ? 2 << 7 : 1 << 7);
    gpuWaitIdle();
    if (what == 'c') {
        GPU_DATA = 0x01000000;
    } else if (what == 'u') {
        GPU_DATA = 0x60123456;
        GPU_DATA = gpuXY(x, OUT_Y);
        GPU_DATA = gpuXY(16, 16);
    } else if (what == 'q' || what == 'p') {
        uint32_t v = four ? 32 << 8 : 0;
        GPU_DATA = 0x2d808080;
        GPU_DATA = gpuXY(x, OUT_Y);
        GPU_DATA = (c << 16) | v;
        GPU_DATA = gpuXY(x + 16, OUT_Y);
        GPU_DATA = (page << 16) | v | 16;
        GPU_DATA = gpuXY(x, OUT_Y + h);
        GPU_DATA = v + (h << 8);
        GPU_DATA = gpuXY(x + 16, OUT_Y + h);
        GPU_DATA = (v + (h << 8)) | 16;
    } else {
        if (what == 'x') GPU_DATA = 0xe3000000 | 900;
        GPU_DATA = 0xe1000400 | page;
        GPU_DATA = 0x65808080;
        GPU_DATA = gpuXY(x, OUT_Y);
        GPU_DATA = (c << 16) | (four ? 32 << 8 : 0);
        GPU_DATA = gpuXY(16, h);
        gpuWaitIdle();
        GPU_DATA = 0xe3000000;
    }
    gpuWaitIdle();
    return h * 16;
}

static void runProgram(unsigned n) {
    const char *p = s_programs[n].steps;
    static uint16_t out[256];
    int count = 0;
    char clut = 0;
    ramsyscall_printf("RUN clut %s\n", p);
    uploadCluts(0);
    gpuUpload(OUT_X, OUT_Y, 16, 16, 0, 0);
    GPU_DATA = 0x01000000;
    while (*p) {
        if (*p == '!') {
            uploadCluts(1);
            p++;
            continue;
        }
        clut = p[1];
        count = step(p[0], clut, p[2] ? SCRATCH_X : OUT_X);
        p += 2;
    }
    gpuRead(OUT_X, OUT_Y, 16, 16, out);
    uint32_t map[8];
    s_clutPixels[n] = count;
    for (int i = 0; i < 8; i++) map[i] = 0;
    for (int i = 0; i < count; i++) {
        int k = i + (clut == 'C' ? 16 : 0);
        if (out[i] == clutColour(0, clut == 'B', k)) {
            s_clutStale[n]++;
            map[i >> 5] |= 1u << (i & 31);
        }
        if (out[i] == clutColour(1, clut == 'B', k)) s_clutFresh[n]++;
    }
    ramsyscall_printf("RESULT clut %s: of %d stale=%d fresh=%d map=%08x %08x %08x %08x %08x %08x %08x %08x px=%04x %04x\n",
                      s_programs[n].steps, count, s_clutStale[n], s_clutFresh[n], map[0], map[1], map[2], map[3], map[4],
                      map[5], map[6], map[7], out[0], out[15]);
}
)

CESTER_BEFORE_ALL(cacheflush,
    s_interruptsWereEnabled = enterCriticalSection();
    GPU_STATUS = 0x00000000;
    ramsyscall_printf("GPUSTAT %08x\n", GPU_STATUS);
    gpuBasicSetup();
    s_timeoutIsSeen = gpuTimeoutIsSeen();
    // Every texel of the 4bpp page is index 1.
    gpuUpload(CLUT_PAGE_X, 0, 16, 16, 0, 0x1111);
    for (int k = 0; k < KINDS; k++) {
        for (int r = 0; r < ROUTES; r++) {
            ramsyscall_printf("RUN %s by %s\n", s_kinds[k], s_routes[r]);
            for (int a = 0; a < AFTERS; a++) run(k, r, a);
        }
    }
    uploadRamps();
    for (unsigned i = 0; i < N_PROGRAMS; i++) runProgram(i);
)

CESTER_AFTER_ALL(cacheflush,
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

// Every wait ended, every read delivered its data, and a wait that cannot end
// is counted.
CESTER_TEST(noTimeouts, cacheflush,
    cester_assert_int_eq(1, s_timeoutIsSeen);
    cester_assert_uint_eq(0, g_gpuTimeouts);
    cester_assert_uint_eq((KINDS * ROUTES * (AFTERS * 4 + 1)) + N_PROGRAMS, g_gpuReads);
)

CESTER_TEST(firstDrawReadsVram, cacheflush,
    cester_assert_uint_eq(64 * KINDS * ROUTES * AFTERS, s_goodFirst);
)

// Without this a change that never happened would pass for a stale cache, and a
// command that did nothing for one that does not flush. For GP0(01h) and
// GP1(01h) this only shows that the far area was left alone.
CESTER_TEST(everyCommandDidItsWork, cacheflush,
    cester_assert_uint_eq(KINDS * ROUTES * AFTERS, s_changeLanded);
    for (int a = 0; a < AFTERS; a++) {
        if (a != GP1_01_CUT) cester_assert_uint_eq(KINDS * ROUTES, s_afterLanded[a]);
    }
)

// GP1(01h) is seen to act because it drops a rectangle whose size word has not
// been sent.
CESTER_TEST(resetDropsACutCommand, cacheflush,
    cester_assert_uint_eq(KINDS * ROUTES, s_afterLanded[GP1_01_CUT]);
)

// A fill or a drawn rectangle over the texels leaves the cache as it is, and
// so do GP1(01h) and a fill or a rectangle elsewhere. Redux has no texture cache.
CESTER_MAYBE_TEST(textureCacheKeepsOldTexels, cacheflush,
    int routes[2] = {BY_FILL, BY_RECT};
    int afters[5] = {NOTHING, GP1_01, GP1_01_CUT, FAR_FILL, FAR_RECT};
    for (int r = 0; r < 2; r++) {
        for (int a = 0; a < 5; a++) cester_assert_char_eq('S', s_second[TEXELS][routes[r]][afters[a]]);
    }
)

CESTER_TEST(clearCacheFlushesTexels, cacheflush,
    for (int r = 0; r < ROUTES; r++) cester_assert_char_eq('F', s_second[TEXELS][r][GP0_01]);
)

// GP0(A0h), GP0(80h) and GP0(C0h) flush the texture cache, also when they touch
// another part of VRAM.
CESTER_TEST(transfersFlushTexels, cacheflush,
    for (int a = 0; a < AFTERS; a++) {
        cester_assert_char_eq('F', s_second[TEXELS][BY_UPLOAD][a]);
        cester_assert_char_eq('F', s_second[TEXELS][BY_COPY][a]);
    }
    int routes[2] = {BY_FILL, BY_RECT};
    int afters[3] = {FAR_UPLOAD, FAR_COPY, FAR_READ};
    for (int r = 0; r < 2; r++) {
        for (int a = 0; a < 3; a++) cester_assert_char_eq('F', s_second[TEXELS][routes[r]][afters[a]]);
    }
)

// The CLUT cache is flushed by GP0(01h) and GP1(00h), and by none of the others,
// not even by an upload over the CLUT itself or by GP1(01h).
CESTER_MAYBE_TEST(clearCacheAndResetFlushTheClut, cacheflush,
    for (int r = 0; r < ROUTES; r++) {
        for (int a = 0; a < AFTERS; a++) {
            cester_assert_char_eq((a == GP0_01 || a == GP1_00 ? 'F' : 'S'), s_second[CLUT][r][a]);
        }
    }
)

// Every pixel is the colour from before the change or the one after it, and
// none is anything else.
CESTER_TEST(clutDrawsUseOldOrNewColours, cacheflush,
    for (unsigned i = 0; i < N_PROGRAMS; i++) {
        const char *p = s_programs[i].steps;
        while (p[1] && p[2]) p++;
        cester_assert_uint_eq((*p == '4' || *p == 'p' ? 16 : 256), s_clutPixels[i]);
        cester_assert_uint_eq(s_clutPixels[i], s_clutStale[i] + s_clutFresh[i]);
    }
)

// The CLUT cache holds 256 colours. It belongs to one CLUT position, except
// that entries 0 to 15 are tracked on their own.
CESTER_MAYBE_TEST(clutCacheHolds256Entries, cacheflush,
    for (unsigned i = 0; i < N_PROGRAMS; i++) cester_assert_uint_eq(s_programs[i].stale, s_clutStale[i]);
)
