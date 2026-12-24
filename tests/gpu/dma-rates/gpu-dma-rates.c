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

// How long DMA2 takes between main RAM and VRAM: GP0(A0h) uploads and GP0(C0h)
// downloads in sync mode 1, by block size, rectangle size and shape. The time
// runs from the CHCR store to the first read of CHCR with bit 24 clear, and the
// smallest of several runs counts.
//
// An upload takes about 10.4 cycles per block and 1.05 per word, so 64x64 pixels
// in the usual blocks of 16 words take 3450 cycles. A download takes about 8
// cycles per block and 1.1 per word, but at least 2.0 to 2.2 per word, or 2.9 to
// 3.1 with the GPU of the SCPH-1000. The display makes no difference.

#include <stdint.h>

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#include "common/hardware/dma.h"
#include "common/hardware/gpu.h"
#include "common/hardware/hwregs.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(

#define P ramsyscall_printf
#define T2V HW_U32(0xbf801120)
#define T2M HW_U32(0xbf801124)
#define BUSY 0x01000000u
#define RUNS 8
#define MAXWORDS 2048

static uint32_t s_in[MAXWORDS] __attribute__((aligned(16)));
static uint32_t s_out[MAXWORDS] __attribute__((aligned(16)));

static void wait(uint32_t bit) {
    uint32_t n = 0;
    while (!(GPU_STATUS & bit) && n < 100000) n++;
}

static __attribute__((noinline)) uint32_t run(uint32_t *buf, uint32_t bs, uint32_t blocks, uint32_t chcr) {
    uint32_t n = 0;
    DMA_CTRL[2].MADR = (uint32_t)buf & 0x1fffffffu;
    DMA_CTRL[2].BCR = (blocks << 16) | bs;
    uint32_t t0 = T2V;
    DMA_CTRL[2].CHCR = chcr;
    while ((DMA_CTRL[2].CHCR & BUSY) && n < 100000) n++;
    uint32_t t = (T2V - t0) & 0xffff;
    if (n >= 100000) DMA_CTRL[2].CHCR = 0;
    return n >= 100000 ? 0 : t;
}

static uint32_t s_up, s_down;

// Uploads w x h pixels and takes them back, both in blocks of bs words.
static int measure(const char *display, uint32_t w, uint32_t h, uint32_t bs) {
    uint32_t words = w * h / 2;
    uint32_t upMax = 0, downMax = 0;
    int good = 0;
    s_up = s_down = 0xffffffffu;
    for (int r = 0; r <= RUNS; r++) {
        for (uint32_t i = 0; i < words; i++) { s_in[i] = 0x00010000u * (i + r) + (i ^ 0x5a5a); s_out[i] = 0; }
        GPU_STATUS = 0x04000000;
        wait(0x04000000);
        GPU_STATUS = 0x04000002;
        GPU_DATA = 0xa0000000;
        GPU_DATA = (256 << 16) | 0;
        GPU_DATA = (h << 16) | w;
        wait(0x10000000);
        uint32_t up = run(s_in, bs, words / bs, 0x01000201);
        GPU_STATUS = 0x04000000;
        wait(0x04000000);
        GPU_DATA = 0xc0000000;
        GPU_DATA = (256 << 16) | 0;
        GPU_DATA = (h << 16) | w;
        GPU_STATUS = 0x04000003;
        wait(0x08000000);
        uint32_t down = run(s_out, bs, words / bs, 0x01000200);
        if (!r) continue;
        if (up < s_up) s_up = up;
        if (up > upMax) upMax = up;
        if (down < s_down) s_down = down;
        if (down > downMax) downMax = down;
        int ok = 1;
        for (uint32_t i = 0; i < words; i++) ok = ok && (((volatile uint32_t *)((uint32_t)s_out | 0xa0000000u))[i] == s_in[i]);
        good += ok;
    }
    P("RATE %s %dx%d bs=%d blocks=%d words=%d: up %d..%d down %d..%d good=%d\n", display, w, h, bs, words / bs, words, s_up, upMax, s_down, downMax, good);
    return good;
}

static int s_old;

// Redux ends an upload after 7 cycles per block and a download after 1 per word.
static void checkTime(uint32_t expected, uint32_t got) {
    if (PCSX_TESTS) return;
    cester_assert_uint_ge(got, expected - expected / 25);
    cester_assert_uint_le(got, expected + expected / 25);
}

static void sweep(const char *display) {
    static const struct { uint8_t bs, w; uint16_t up, down, downOld; } sizes[] = {
        {1, 64, 23350, 18740, 18740},
        {2, 64, 13400, 10500, 10500},
        {4, 64, 7330, 6835, 6835},
        {8, 64, 4730, 4200, 5970},
        {12, 48, 2980, 3255, 4520},
        {16, 64, 3470, 4447, 6450},
    };
    for (unsigned i = 0; i < 6; i++) {
        cester_assert_int_eq(RUNS, measure(display, sizes[i].w, 64, sizes[i].bs));
        checkTime(sizes[i].up, s_up);
        checkTime(s_old ? sizes[i].downOld : sizes[i].down, s_down);
    }
    // 2048 pixels in other shapes. Narrow ones cost up to a fifth more.
    for (unsigned w = 16; w <= 1024; w *= 2) {
        cester_assert_int_eq(RUNS, measure(display, w, 2048 / w, 16));
        if (w < 128) continue;
        checkTime(1725, s_up);
        checkTime(s_old ? 3045 : 2207, s_down);
    }
}

static int s_crit;
static uint32_t s_dpcr;

)

CESTER_BEFORE_ALL(gpu_dma_rates,
    s_crit = enterCriticalSection();
    s_dpcr = DPCR;
    DPCR |= 0x00000800;
    T2M = 0;
    GPU_STATUS = 0;
    // The newer GPU answers 2 here, the one in the SCPH-1000 doesn't answer.
    GPU_STATUS = 0x10000007;
    s_old = (GPU_DATA & 0xffffff) != 2;
)

CESTER_AFTER_ALL(gpu_dma_rates,
    GPU_STATUS = 0;
    DPCR = s_dpcr;
    if (s_crit) leaveCriticalSection();
)

CESTER_TEST(displayOff, gpu_dma_rates,
    GPU_STATUS = 0x03000001;
    sweep("off");
)

CESTER_TEST(displayOn, gpu_dma_rates,
    GPU_STATUS = 0x05000000;
    GPU_STATUS = 0x06000000 | 608 | ((608 + 2560) << 12);
    GPU_STATUS = 0x07000000 | 16 | (256 << 10);
    GPU_STATUS = 0x08000001;
    GPU_STATUS = 0x03000000;
    sweep("on");
)
