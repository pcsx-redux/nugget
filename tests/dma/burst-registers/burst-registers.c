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
 * What MADR and BCR hold after a sync mode 0 DMA (burst), and where a second one goes when only CHCR is written again.
 *
 * Sony's CdGetSector() sets MADR and BCR, waits for data, and starts DMA3 with CHCR = 11000000h. When an interrupt
 * handler calls it in between, the interrupted call starts with the registers that the handler's transfer left behind.
 */

#include <stdint.h>

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "common/hardware/dma.h"
#include "common/hardware/hwregs.h"
#include "common/syscalls/syscalls.h"

#define T_GP1 (*(volatile uint32_t *)0x1f801814)
#define T_SPUADDR (*(volatile uint16_t *)0x1f801da6)
#define T_SPUCNT (*(volatile uint16_t *)0x1f801daa)
#define T_SPUSTAT (*(volatile uint16_t *)0x1f801dae)

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
    enum { WORDS = 8, ALL = 64 };
    static uint32_t s_buf[ALL] __attribute__((aligned(16)));
    static int s_ie = 0;
    static uint32_t s_dpcr = 0;

    static void fill(uint32_t value) {
        for (unsigned i = 0; i < ALL; i++) ((volatile uint32_t *)s_buf)[i] = value;
    }

    // Returns whether the channel went idle.
    static int start(unsigned n, uint32_t chcr) {
        DMA_CTRL[n].CHCR = chcr;
        for (unsigned i = 0; i < 100000; i++) {
            if (!(DMA_CTRL[n].CHCR & 0x01000000)) return 1;
        }
        DMA_CTRL[n].CHCR = 0;
        return 0;
    }

    static void spuMode(unsigned mode) {
        T_SPUCNT = (T_SPUCNT & ~0x30) | (mode << 4);
        for (unsigned i = 0; (i < 10000) && ((T_SPUSTAT & 0x30) != (mode << 4)); i++);
    }

    // One burst, then MADR and BCR relative to what was written.
    static int s_idle;
    static uint32_t s_moved;
    static uint32_t s_bcr;
    static void burst(unsigned n, uint32_t chcr, uint32_t bcr, const char *name) {
        const uint32_t madr = (uint32_t)s_buf & 0xffffff;
        DMA_CTRL[n].MADR = madr;
        DMA_CTRL[n].BCR = bcr;
        s_idle = start(n, chcr);
        s_moved = DMA_CTRL[n].MADR - madr;
        s_bcr = DMA_CTRL[n].BCR;
        ramsyscall_printf("OBS %s: idle=%d MADR+%x BCR %08x->%08x CHCR %08x->%08x\n", name, s_idle, s_moved, bcr, s_bcr,
                          chcr, DMA_CTRL[n].CHCR);
    }
)

CESTER_BEFORE_ALL(burst_registers,
    s_ie = enterCriticalSection();
    s_dpcr = DPCR;
    DPCR = 0x0bbbbbbb;
)

CESTER_AFTER_ALL(burst_registers,
    DPCR = s_dpcr;
    if (s_ie) leaveCriticalSection();
)

CESTER_MAYBE_TEST(cd_burst, burst_registers,
    burst(3, 0x11000000, 0x00010000 | WORDS, "cd_burst");
    cester_assert_int_eq(1, s_idle);
    cester_assert_uint_eq(0, s_moved);
    cester_assert_uint_eq(0x00010008, s_bcr);
)

CESTER_TEST(cd_burst_chopped, burst_registers,
    burst(3, 0x11400100, 0x00010000 | WORDS, "cd_burst_chopped");
    cester_assert_int_eq(1, s_idle);
    cester_assert_uint_eq(32, s_moved);
    cester_assert_uint_eq(0x00010000, s_bcr);
)

// Only CHCR is written for the second burst.
CESTER_MAYBE_TEST(cd_burst_again, burst_registers,
    fill(0x5a5aa5a5);
    burst(3, 0x11000000, 0x00010000 | WORDS, "cd_burst_first");
    fill(0x5a5aa5a5);
    int idle = start(3, 0x11000000);
    unsigned first = 0;
    unsigned rest = 0;
    for (unsigned i = 0; i < ALL; i++) {
        if (((volatile uint32_t *)s_buf)[i] == 0x5a5aa5a5) continue;
        if (i < WORDS) first++; else rest++;
    }
    ramsyscall_printf("OBS cd_burst_again: idle=%d words written: %u of the first %u, %u after them, MADR+%x BCR %08x\n", idle,
                      first, WORDS, rest, DMA_CTRL[3].MADR - ((uint32_t)s_buf & 0xffffff), DMA_CTRL[3].BCR);
    cester_assert_int_eq(1, idle);
    // Nothing was read from the disc, so what the words are, or whether an emulator writes any, doesn't matter here.
    cester_assert_uint_eq(0, rest);
    cester_assert_uint_eq((uint32_t)s_buf & 0xffffff, DMA_CTRL[3].MADR);
)

CESTER_TEST(gpu_burst, burst_registers,
    fill(0);
    T_GP1 = 0x04000002;
    burst(2, 0x11000001, 0x00010000 | WORDS, "gpu_burst");
    cester_assert_int_eq(1, s_idle);
    cester_assert_uint_eq(0, s_moved);
    cester_assert_uint_eq(0x00010008, s_bcr);
)

CESTER_TEST(gpu_burst_chopped, burst_registers,
    fill(0);
    T_GP1 = 0x04000002;
    burst(2, 0x11400101, 0x00010000 | WORDS, "gpu_burst_chopped");
    T_GP1 = 0x04000000;
    cester_assert_int_eq(1, s_idle);
    cester_assert_uint_eq(32, s_moved);
    cester_assert_uint_eq(0x00010000, s_bcr);
)

CESTER_TEST(spu_burst, burst_registers,
    fill(0);
    spuMode(0);
    T_SPUADDR = 0x1000 >> 3;
    spuMode(2);
    burst(4, 0x11000001, 0x00010000 | WORDS, "spu_burst");
    spuMode(0);
    cester_assert_int_eq(1, s_idle);
    cester_assert_uint_eq(0, s_moved);
    cester_assert_uint_eq(0x00010008, s_bcr);
)
