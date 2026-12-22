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
 * Which GP1 commands read the internal registers, and what the two VRAM size
 * commands and the GPU detection routine do on each GPU.
 * - GP1(11h..1Fh) are mirrors of GP1(10h). The index is 4 bits wide on v2 and
 *   3 bits on v0. The bits above it do not count.
 * - GP1(09h).0 opens the upper half of VRAM on v2 only. GP1(20h) does nothing
 *   on v0 and v2.
 * - The detection routine tells a v0 GPU from a v1 one by GPUSTAT.12, which on
 *   v0 is the mask check bit of GP0(E6h).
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
#include "common/hardware/dma.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
static int s_interruptsWereEnabled;
static int s_v0;

static uint32_t s_tab[16][16];
static uint32_t s_high[16][21];
static uint32_t s_stat[4][3];
static uint32_t s_field[4][4];
static uint16_t s_bank[4][4];
static int s_det[6];

static void settle(void) {
    for (volatile int k = 0; k < 2000; k++);
}

static uint32_t query(uint32_t word) {
    GPU_STATUS = word;
    settle();
    return GPU_DATA;
}

// A known GPUREAD value first, so an index that returns nothing shows it.
static uint32_t ask(uint32_t word) {
    query(0x10000005);
    return query(word);
}

static void fields(void) {
    GPU_DATA = 0xe20abcde;
    GPU_DATA = 0xe3014a31;
    GPU_DATA = 0xe402d2c7;
    GPU_DATA = 0xe52aaaaa;
    gpuWaitIdle();
    settle();
}

static void put(int y, uint16_t v) {
    uint16_t px[2] = {v, v};
    gpuUpload(512, y, 2, 1, px, 0);
}

static uint16_t get(int y) {
    uint16_t px[2] = {0x1111, 0x1111};
    gpuRead(512, y, 2, 1, px);
    return px[0];
}

// The GP1(10h) index 7 routine from the GPU versions page.
static int detect(void) {
    GPU_STATUS = 0x10000004;
    GPU_STATUS = 0x10000007;
    if ((GPU_DATA & 0x00ffffff) == 2) return 2;
    GPU_DATA = (GPU_STATUS & 0x3fff) | 0xe1001000;
    (void)GPU_DATA;
    return GPU_STATUS & 0x1000 ? 1 : 0;
}

// GPUREAD after GP1(10h) with index i, with 2AAAAAh in it before.
static uint32_t expected(int i) {
    uint32_t keep = 0x2aaaaa;
    uint32_t mask = s_v0 ? 0x7ffff : 0xfffff;
    if (s_v0) i &= 7;
    switch (i) {
        case 2: return (keep & ~0xfffff) | 0xabcde;
        case 3: return (keep & ~mask) | 0x14a31;
        case 4: return (keep & ~mask) | 0x2d2c7;
        case 7: return s_v0 ? keep : 2;
        case 8: return 0;
        default: return keep;
    }
}
)

CESTER_BEFORE_ALL(gp1query,
    s_interruptsWereEnabled = enterCriticalSection();
    IMASK = 0;
    GPU_STATUS = 0x00000000;
    for (volatile int k = 0; k < 40000; k++);
    s_v0 = (GPU_STATUS & 0x2000) == 0;
    ramsyscall_printf("GPUSTAT %08x v0=%d\n", GPU_STATUS, s_v0);

    gpuBasicSetup();
    fields();
    for (int c = 0; c < 16; c++) {
        ramsyscall_printf("Q %02xh", 0x10 + c);
        for (int i = 0; i < 16; i++) {
            s_tab[c][i] = ask(0x10000000 | (c << 24) | i);
            ramsyscall_printf(" %08x", s_tab[c][i]);
        }
        ramsyscall_printf("\n");
    }
    for (int c = 0; c < 16; c++) {
        int diff = 0;
        for (int b = 3; b < 24; b++) {
            s_high[c][b - 3] = ask(0x10000004 | (c << 24) | (1u << b));
            if (s_high[c][b - 3] != s_tab[0][4]) diff++;
        }
        ramsyscall_printf("HIGH %02xh bit3=%08x bit4=%08x bit23=%08x not-index4=%d\n", 0x10 + c, s_high[c][0],
                          s_high[c][1], s_high[c][20], diff);
    }
    ramsyscall_printf("ALL %08x %08x %08x\n", ask(0x1000fff4), ask(0x10fffff4), ask(0x1ffffff4));

    const uint32_t s_vram[4] = {0x09000000, 0x09000001, 0x20000501, 0x20000504};
    for (int k = 0; k < 4; k++) {
        ramsyscall_printf("RUN vram size %08x\n", s_vram[k]);
        GPU_STATUS = 0x09000000;
        gpuBasicSetup();
        settle();
        s_stat[k][0] = GPU_STATUS;
        GPU_STATUS = s_vram[k];
        settle();
        s_stat[k][1] = GPU_STATUS;
        GPU_DATA = 0xe1000c05;
        settle();
        s_stat[k][2] = GPU_STATUS;
        put(0, 0x1234);
        put(512, 0x5edc);
        s_bank[k][0] = get(0);
        s_bank[k][1] = get(512);
        put(0, 0x2345);
        s_bank[k][2] = get(0);
        s_bank[k][3] = get(512);
        GPU_DATA = 0xe3ffffff;
        GPU_DATA = 0xe4ffffff;
        GPU_DATA = 0xe5ffffff;
        settle();
        s_field[k][0] = (query(0x10000005), query(0x10000003));
        s_field[k][1] = (query(0x10000005), query(0x10000004));
        s_field[k][2] = query(0x10000005);
        s_field[k][3] = query(0x10000007);
        ramsyscall_printf("SIZE %08x stat %08x %08x e1 %08x px %04x %04x %04x %04x idx3-7 %08x %08x %08x %08x\n", s_vram[k],
                          s_stat[k][0], s_stat[k][1], s_stat[k][2], s_bank[k][0], s_bank[k][1], s_bank[k][2],
                          s_bank[k][3], s_field[k][0], s_field[k][1], s_field[k][2], s_field[k][3]);
    }
    GPU_STATUS = 0x09000000;

    for (int k = 0; k < 6; k++) {
        GPU_STATUS = 0x00000000;
        settle();
        GPU_DATA = 0xe6000000 | (k < 4 ? k : 0);
        GPU_DATA = 0xe4000000 | (k == 4 ? 2 : 0x3bd3f);
        settle();
        // The bits above the answer of index 4 come from here.
        query(0x10000005);
        uint32_t stat = GPU_STATUS;
        s_det[k] = detect();
        ramsyscall_printf("DETECT arm=%d stat=%08x result=%d after=%08x\n", k, stat, s_det[k], GPU_STATUS);
    }
)

CESTER_AFTER_ALL(gp1query,
    GPU_STATUS = 0x00000000;
    GPU_STATUS = 0x09000000;
    GPU_STATUS = 0x08000000;
    GPU_STATUS = 0x03000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(noTimeouts, gp1query,
    cester_assert_uint_eq(0, g_gpuTimeouts);
    cester_assert_uint_eq(16, g_gpuReads);
)

CESTER_MAYBE_TEST(indicesOfGp1_10h, gp1query,
    for (int i = 0; i < 16; i++) cester_assert_uint_eq(expected(i), s_tab[0][i]);
)

CESTER_MAYBE_TEST(gp1_11hTo1FhAreMirrors, gp1query,
    for (int c = 1; c < 16; c++) {
        for (int i = 0; i < 16; i++) cester_assert_uint_eq(expected(i), s_tab[c][i]);
    }
)

// Bits 4-23 of the index do not count. Bit 3 counts on v2 only.
CESTER_MAYBE_TEST(indexBits4To23AreIgnored, gp1query,
    for (int c = 0; c < 16; c++) {
        cester_assert_uint_eq(expected(12), s_high[c][0]);
        for (int b = 4; b < 24; b++) cester_assert_uint_eq(expected(4), s_high[c][b - 3]);
    }
)

// Only GP1(09h).0 on a v2 GPU changes what line 512 is.
CESTER_MAYBE_TEST(vramSizeCommands, gp1query,
    for (int k = 0; k < 4; k++) {
        int gate = k == 1 && !s_v0;
        cester_assert_uint_eq(gate ? 0x1234 : 0x5edc, s_bank[k][0]);
        cester_assert_uint_eq(gate ? 0xffff : 0x5edc, s_bank[k][1]);
        cester_assert_uint_eq(0x2345, s_bank[k][2]);
        cester_assert_uint_eq(gate ? 0xffff : 0x2345, s_bank[k][3]);
        cester_assert_uint_eq((s_stat[k][0] & 0x7fffffff), (s_stat[k][1] & 0x7fffffff));
        cester_assert_uint_eq((gate ? 0x8405 : 0x0405), (s_stat[k][2] & 0x87ff));
    }
)

CESTER_MAYBE_TEST(registerWidthsStay, gp1query,
    for (int k = 1; k < 4; k++) {
        for (int i = 0; i < 4; i++) cester_assert_uint_eq((s_field[0][i] & 0x3fffff), (s_field[k][i] & 0x3fffff));
    }
)

// The bit the routine tests is the mask check bit of GP0(E6h) on a v0 GPU.
CESTER_MAYBE_TEST(detectionRoutine, gp1query,
    static const int v0[6] = {0, 0, 1, 1, 2, 0};
    for (int k = 0; k < 6; k++) cester_assert_int_eq(s_v0 ? v0[k] : 2, s_det[k]);
)
