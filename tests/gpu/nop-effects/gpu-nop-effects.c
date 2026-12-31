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

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "../common/gpu-readback.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

/* Does a command that looks like a GP0(00h) do anything?
 *
 * gpu/nop covers what can be read back right after one: GPUSTAT, the GP1(10h)
 * registers and VRAM. This is about what only shows later: the texture and CLUT
 * cache, the commands after it, and a command that is being drawn.
 *
 * GP0(03h) is not one of them. On v2 GPUs, bits 0 to 3 add time to each row of
 * pixels that is drawn, and GP1(00h) doesn't take that back.
 */

CESTER_BODY(
#define T2_VALUE HW_U32(0xbf801120)
#define T2_MODE HW_U32(0xbf801124)
#define NONE 0xffffffff
#define PARAMS 5

    static const uint32_t s_params[PARAMS] = {0x000000, 0xffffff, 0x08a16c, 0x555555, 0x000001};
    static uint8_t s_ops[64];
    static int s_opCount;
    static uint16_t s_pixels[256 * 64];
    static uint16_t s_texture[64 * 64];
    static int s_v2;
    static int s_failed;
    static int s_runs;
    static int s_interruptsWereEnabled;
    static uint32_t s_oldIMASK;

    static void pause(int n) { for (int i = 0; i < n; i++) (void)GPU_STATUS; }

    static uint32_t hash(int x, int y) {
        uint32_t h = 0x811c9dc5;
        for (int row = 0; row < 256; row += 64) {
            gpuRead(x, y + row, 256, 64, s_pixels);
            for (int i = 0; i < 256 * 64; i++) h = (h ^ s_pixels[i]) * 0x01000193;
        }
        return h;
    }

    static void fill(int x, int y, int w, int h, uint32_t color) {
        GPU_DATA = 0x02000000 | color;
        GPU_DATA = gpuXY(x, y);
        GPU_DATA = gpuXY(w, h);
        gpuWaitIdle();
    }

    static void sprite(int clut, int x) {
        GPU_DATA = 0xe1000400 | (clut ? 512 / 64 : (2 << 7) | (640 / 64));
        GPU_DATA = 0x65808080;
        GPU_DATA = gpuXY(x, 400);
        GPU_DATA = (490 << 6) << 16;
        GPU_DATA = gpuXY(8, 8);
        gpuWaitIdle();
    }

    // Draws a sprite, changes its texels or its CLUT, sends op, draws it again.
    // Returns 1 if the second one is drawn from the cache, 0 if not, -1 for a mix.
    static int fromCache(int clut, uint32_t op, int times) {
        uint16_t second[64];
        int x = clut ? 0 : 640;
        int y = clut ? 490 : 0;
        int h = clut ? 1 : 16;
        gpuBasicSetup();
        gpuUpload(512, 0, 16, 16, 0, 0x1111);
        gpuUpload(x, y, 16, h, 0, 0x1234);
        fill(304, 400, 32, 8, 0);
        GPU_DATA = 0x01000000;
        gpuWaitIdle();
        sprite(clut, 304);
        fill(x, y, 16, h, 0x808080);
        for (int i = 0; i < times; i++) if (op != NONE) GPU_DATA = op;
        gpuWaitIdle();
        sprite(clut, 320);
        gpuRead(320, 400, 8, 8, second);
        int before = 0;
        int after = 0;
        for (int i = 0; i < 64; i++) {
            before += second[i] == 0x1234;
            after += second[i] == 0x4210;
        }
        return before == 64 ? 1 : after == 64 ? 0 : -1;
    }

    // One of each kind of command.
    static const uint32_t s_picture[][9] = {
        {9, 0x34808080, 0x000a000a, 0x00000000, 0x00ff4020, 0x000c005a, 0x014a001e, 0x002040ff, 0x0050000c},
        {8, 0x3a3060f0, 0x000a0064, 0x0010f020, 0x000c00aa, 0x00f01080, 0x00460060, 0x00405060, 0x004b00af},
        {4, 0x52ff8040, 0x000a00b4, 0x004080ff, 0x003c00f0},
        {7, 0x5a203040, 0x004600b4, 0x00f0a040, 0x005a00f0, 0x0030c0f0, 0x006e00be, 0x55555555},
        {4, 0x66c0a080, 0x0064000a, 0x00000302, 0x001b001d},
        {3, 0x62405060, 0x006e001e, 0x00210028},
        {2, 0x68f0f0f0, 0x008200c8},
        {3, 0x02605040, 0x00780060, 0x00140020},
        {4, 0x80000000, 0x00000280, 0x0078008c, 0x001d001f},
        {5, 0xa0000000, 0x008c00b4, 0x00020002, 0x11112222, 0x33334444},
    };

    // Draws them all with op straight ahead of each, dithered, with a texture
    // window, a drawing area and an offset.
    static uint32_t picture(uint32_t op, int times) {
        gpuBasicSetup();
        gpuUpload(640, 0, 64, 64, s_texture, 0);
        fill(0, 0, 256, 256, 0x102030);
        GPU_DATA = 0xe1000600 | (2 << 7) | (640 / 64);
        GPU_DATA = 0xe3000000 | (4 << 10) | 4;
        GPU_DATA = 0xe4000000 | (250 << 10) | 250;
        GPU_DATA = 0xe5000000 | (2 << 11) | 3;
        GPU_DATA = 0xe2000401;
        for (unsigned c = 0; c < sizeof(s_picture) / sizeof(s_picture[0]); c++) {
            gpuWaitIdle();
            for (int i = 0; i < times; i++) GPU_DATA = op;
            for (unsigned i = 1; i <= s_picture[c][0] && i < 9; i++) GPU_DATA = s_picture[c][i];
            // The last word of the 9 word triangle.
            if (s_picture[c][0] == 9) GPU_DATA = 0x00001e00;
        }
        gpuWaitIdle();
        return hash(0, 0);
    }

    // Slow commands: textured triangle, quad, copy, sprite.
#define SLOWS 4
    static const uint32_t s_slow[SLOWS][10] = {
        {9, 0x34808080, 0x00000100, 0x00000000, 0x00ff4020, 0x000501ff, 0x030a003c, 0x002040ff, 0x00ff0104, 0x00003c00},
        {5, 0x28405060, 0x00000100, 0x000501ff, 0x00ff0104, 0x00fa01f9},
        {4, 0x80000000, 0x00000280, 0x00000100, 0x00c800ff},
        {4, 0x64808080, 0x00000100, 0x00000000, 0x00ff00ff},
    };
    static uint32_t s_time;

    // Sends op 12 times while one of them is drawn. s_time is how long it took.
    static uint32_t during(int k, uint32_t op, int gap) {
        gpuBasicSetup();
        fill(256, 0, 256, 256, 0);
        GPU_DATA = 0xe1000600 | (2 << 7) | (640 / 64);
        GPU_DATA = 0x01000000;
        gpuWaitIdle();
        T2_MODE = 0x200;
        T2_VALUE = 0;
        for (unsigned i = 1; i <= s_slow[k][0]; i++) GPU_DATA = s_slow[k][i];
        for (int i = 0; i < 12; i++) {
            pause(gap);
            if (op != NONE) GPU_DATA = op;
        }
        while ((GPU_STATUS & 0x14000000) != 0x14000000);
        s_time = (T2_VALUE & 0xffff) * 8;
        return hash(256, 0);
    }

    // The average time of a 64x200 rectangle.
    static uint32_t rectangleTime(void) {
        uint32_t sum = 0;
        for (int i = 0; i < 64; i++) {
            gpuWaitIdle();
            T2_MODE = 0;
            T2_VALUE = 0;
            GPU_DATA = 0x60405060;
            GPU_DATA = gpuXY(0, 0);
            GPU_DATA = gpuXY(64, 200);
            while ((GPU_STATUS & 0x14000000) != 0x14000000);
            sum += T2_VALUE & 0xffff;
        }
        return sum / 64;
    }

    static void fail(const char *what, uint32_t op, int a, int b) {
        s_failed++;
        ramsyscall_printf("%s: %08x %d %d\n", what, op, a, b);
    }
)

CESTER_BEFORE_ALL(nop_effects,
    s_interruptsWereEnabled = enterCriticalSection();
    s_oldIMASK = IMASK;
    IMASK = 0;
    GPU_STATUS = 0x00000000;
    GPU_STATUS = 0x10000007;
    s_v2 = (GPU_DATA & 0xffffff) == 2;
    for (int op = 0; op <= 0xff; op++) {
        if (op == 0 || (op >= 0x04 && op <= 0x1e) || op == 0xe0 || op >= 0xe7) s_ops[s_opCount++] = op;
    }
    for (int i = 0; i < 64 * 64; i++) s_texture[i] = ((i * 0x9e37) ^ (i >> 3)) | 1;
)

CESTER_AFTER_ALL(nop_effects,
    GPU_DATA = 0x03000000;
    GPU_STATUS = 0x00000000;
    IREG = 0;
    IMASK = s_oldIMASK;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_BEFORE_EACH(nop_effects, testname, testindex,
    g_gpuTimeouts = 0;
    s_failed = 0;
    s_runs = 0;
)

// GP0(01h) shows that the sprites tell a flush.
CESTER_MAYBE_TEST(caches_are_kept, nop_effects,
    for (int clut = 0; clut < 2; clut++) {
        cester_assert_int_eq(1, fromCache(clut, NONE, 0));
        cester_assert_int_eq(0, fromCache(clut, 0x01000000, 1));
        for (int o = 0; o < s_opCount; o++) for (int p = 0; p < PARAMS; p++) {
            uint32_t op = ((uint32_t)s_ops[o] << 24) | s_params[p];
            int cached = fromCache(clut, op, p & 1 ? 12 : 1);
            if (cached != 1) fail("clut, cached", op, clut, cached);
            s_runs++;
        }
    }
    cester_assert_int_eq(2 * PARAMS * 54, s_runs);
    cester_assert_int_eq(0, s_failed);
    cester_assert_uint_eq(0, g_gpuTimeouts);
)

// GP0(E1h) to GP0(E6h) show that the picture tells a changed setting.
CESTER_TEST(next_command_is_the_same, nop_effects,
    static const uint32_t settings[] = {0xe1000000, 0xe2000421, 0xe3001010, 0xe4010050, 0xe5001802, 0xe6000001};
    uint32_t expected = picture(0, 0);
    cester_assert_uint_eq(expected, picture(0, 0));
    for (int i = 0; i < 6; i++) if (picture(settings[i], 1) == expected) fail("not seen", settings[i], 0, 0);
    for (int o = 0; o < s_opCount; o++) for (int p = 0; p < PARAMS; p++) {
        uint32_t op = ((uint32_t)s_ops[o] << 24) | s_params[p];
        if (picture(op, p & 1 ? 7 : 1) != expected) fail("picture", op, 0, 0);
        s_runs++;
    }
    cester_assert_int_eq(PARAMS * 54, s_runs);
    cester_assert_int_eq(0, s_failed);
    cester_assert_uint_eq(0, g_gpuTimeouts);
)

// Neither what is being drawn nor its time changes.
CESTER_MAYBE_TEST(command_being_drawn_is_the_same, nop_effects,
    gpuBasicSetup();
    gpuUpload(640, 0, 64, 64, s_texture, 0);
    for (int k = 0; k < SLOWS; k++) {
        uint32_t expected = during(k, NONE, 60);
        uint32_t low = s_time;
        uint32_t high = s_time;
        for (int i = 0; i < 20; i++) {
            if (during(k, NONE, 60) != expected) fail("not stable", 0, k, 0);
            if (s_time < low) low = s_time;
            if (s_time > high) high = s_time;
        }
        for (int o = 0; o < s_opCount; o++) for (int p = 0; p < PARAMS; p++) {
            uint32_t op = ((uint32_t)s_ops[o] << 24) | s_params[p];
            if (during(k, op, 60) != expected) fail("drawn", op, k, 0);
            if (s_time + 60 < low || s_time > high + 60) fail("time", op, k, (int)(s_time - low));
            s_runs++;
        }
    }
    cester_assert_int_eq(SLOWS * PARAMS * 54, s_runs);
    cester_assert_int_eq(0, s_failed);
    cester_assert_uint_eq(0, g_gpuTimeouts);
)

// 1 CPU cycle per row and step on v2 GPUs, nothing on v0 ones.
CESTER_MAYBE_TEST(time_added_by_gp0_03h, nop_effects,
    gpuBasicSetup();
    GPU_DATA = 0x03000000;
    uint32_t without = rectangleTime();
    static const uint8_t steps[] = {1, 2, 4, 8, 15};
    for (int i = 0; i < 5; i++) {
        GPU_DATA = 0x03000000 | steps[i];
        int added = (int)(rectangleTime() - without);
        int expected = s_v2 ? steps[i] * 200 : 0;
        if (added < expected - 100 || added > expected + 100) fail("added, expected", steps[i], added, expected);
    }
    // The other bits do nothing.
    GPU_DATA = 0x03fffff0;
    int added = (int)(rectangleTime() - without);
    if (added < -100 || added > 100) fail("added, expected", 0xfffff0, added, 0);
    // A reset doesn't clear it.
    GPU_DATA = 0x0300000f;
    gpuWaitIdle();
    gpuBasicSetup();
    added = (int)(rectangleTime() - without);
    if ((added > 2000) != s_v2) fail("after GP1(00h)", 15, added, s_v2 * 3000);
    GPU_DATA = 0x03000000;
    added = (int)(rectangleTime() - without);
    if (added < -100 || added > 100) fail("added, expected", 0, added, 0);
    cester_assert_int_eq(0, s_failed);
    cester_assert_uint_eq(0, g_gpuTimeouts);
)
