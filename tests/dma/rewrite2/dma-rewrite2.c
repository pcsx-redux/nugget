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

// Channel registers written while a sync-1 transfer waits between blocks.
//
//   c_* arms: DMA2, 4 blocks of 8 into a 16x4 VRAM rectangle, block 0 forced
//     with GP1(04h)=0, then CHCR written with bit 24 kept (c_none writes
//     nothing, c_same the same value, c_step sets bit 1, c_dir clears bit 0,
//     c_dirstep does both), then GP1(04h)=2. 8 CPU filler words complete the
//     rectangle before the readback.
//   s_* arms: DMA4, 4 blocks of 4 into SPU RAM, block 0 forced with the SPUCNT
//     transfer mode at stop, then MADR and/or BCR written, then mode 2.
//   *_cancel arms: bit 24 cleared during the same pause, then the request comes
//     on with the channel stopped, then bit 24 is set again. s_cancelnew gives
//     the second start a new MADR and BCR.
//     On an SCPH-1000, 1001, 5501 and 7001 the stopped channel moves nothing,
//     and the second start goes on from the MADR and BCR it finds.
//
// On an SCPH-1000, 5501 and 7001: CHCR reads back as written and bits 0 and 1
// apply from the next block. Bit 1 makes the remaining blocks step down from
// the current MADR; clearing bit 0 makes them write RAM with what GPUREAD
// returns. DMA4 follows a rewritten MADR and BCR like DMA2 does. The c_* arms
// assert that the forced block clears CHCR bit 28 and the transfer completes;
// the walk and BUF lines carry the rest. The block forced while the SPU is
// stopped advances MADR but its words do not land, so s_pause and s_bcr start
// at A4. The s_* arms assert every word read back from SPU RAM.
// p8 and s_plain are the controls.

#include <stdint.h>

#include "common/hardware/dma.h"
#include "common/hardware/hwregs.h"
#include "common/syscalls/syscalls.h"
#include "gpu-dma-harness.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(

// CHCR rewritten (bit 24 kept) while DMA2 waits between blocks. 4 blocks of 8
// into a 16x4 rect, block 0 forced with GP1(04h)=0, then the CHCR write, then
// GP1(04h)=2. 8 filler words before the readback so no partial row is held.
static uint32_t s_cw, s_cr, s_cEnd, s_mEnd, s_bEnd;
static int s_bufChanged;
// 1 if a stopped channel left MADR and BCR where the pause had them.
static int s_held;
static uint32_t s_mStop, s_bStop, s_cStop;
// Gives a stopped channel, its request on, the time to move if it is going to.
static void checkHeld(int channel, uint32_t madr, uint32_t bcr) {
    for (int i = 0; i < 20000; i++) __asm__ volatile("");
    s_mStop = DMA_CTRL[channel].MADR;
    s_bStop = DMA_CTRL[channel].BCR;
    s_cStop = DMA_CTRL[channel].CHCR;
    s_held = s_mStop == madr && s_bStop == bcr;
}
static void chcrArm(uint32_t newChcr, const char *name) {
    ramsyscall_printf("STEP %s begin\n", name);
    start(16, 4);
    DMA_CTRL[DMA_GPU].BCR = (4 << 16) | 8;
    int w = 0;
    while (w < LIMIT && !(GP1 & 0x10000000)) w++;
    DMA_CTRL[DMA_GPU].CHCR = 0x11000201;
    int i = 0;
    while (i < LIMIT && (DMA_CTRL[DMA_GPU].CHCR & 0x10000000)) i++;
    s_stepOk = w < LIMIT && i < LIMIT;
    for (i = 0; i < 2000; i++) __asm__ volatile("");
    uint32_t m1 = DMA_CTRL[DMA_GPU].MADR, c1 = DMA_CTRL[DMA_GPU].CHCR;
    s_cw = newChcr;
    if (newChcr) DMA_CTRL[DMA_GPU].CHCR = newChcr;
    s_cr = DMA_CTRL[DMA_GPU].CHCR;
    s_held = 0;
    if (newChcr == 0x00000201) {
        GP1 = 0x04000002;
        checkHeld(DMA_GPU, m1, (3 << 16) | 8);
        ramsyscall_printf("OBS %s stopped MADR %08x BCR %08x CHCR %08x held %d\n", name, s_mStop, s_bStop, s_cStop, s_held);
        DMA_CTRL[DMA_GPU].CHCR = 0x01000201;
    } else {
        GP1 = 0x04000002;
    }
    waitDone();
    for (i = 0; i < 2000; i++) __asm__ volatile("");
    s_cEnd = DMA_CTRL[DMA_GPU].CHCR;
    s_mEnd = DMA_CTRL[DMA_GPU].MADR;
    s_bEnd = DMA_CTRL[DMA_GPU].BCR;
    s_bufChanged = 0;
    for (i = 0; i < 64; i++)
        if (bufA[i] != (((uint32_t)(0xa000 + 2 * i + 1) << 16) | (0xa000 + 2 * i))) s_bufChanged++;
    ramsyscall_printf("OBS %s paused MADR %08x CHCR %08x wrote %08x read %08x end %s MADR %08x BCR %08x CHCR %08x bufA %08x bufChanged %d\n",
                      name, m1, c1, s_cw, s_cr, s_done ? "done" : "stuck", s_mEnd, s_bEnd, s_cEnd,
                      (uint32_t)(uintptr_t)bufA & 0xffffff, s_bufChanged);
    if (s_bufChanged) {
        ramsyscall_printf("BUF %s", name);
        for (i = 0; i < 64; i++) ramsyscall_printf(" %08x", bufA[i]);
        ramsyscall_printf("\n");
    }
    cpuFeed(8);
    waitIdle();
    readGuard();
    walk(name);
    GP1 = 0x01000000;
    GP1 = 0;
}

// DMA4 (SPU) MADR/BCR rewritten while the channel waits between blocks.
#define SPUCNT (*(volatile uint16_t *)0x1f801daa)
#define SPUSTAT (*(volatile uint16_t *)0x1f801dae)
#define SPU_ADDR (*(volatile uint16_t *)0x1f801da6)
#define SPU_TCTRL (*(volatile uint16_t *)0x1f801dac)
#define SPU_BASE 0x10000u
// DMA from the SPU needs bits 24-27 of the DEV4 Delay/Size register non-zero.
// With the BIOS value 200931E1h the words arrive one halfword late.
#define SPU_DELAY (*(volatile uint32_t *)0x1f801014)
static uint32_t s_sA[16] __attribute__((aligned(4)));
static uint32_t s_sB[16] __attribute__((aligned(4)));
static uint32_t s_sFill[32] __attribute__((aligned(4)));
static uint32_t s_sOut[32] __attribute__((aligned(4)));
static int spuMode(unsigned mode) {
    SPUCNT = (SPUCNT & ~0x0030u) | (mode << 4);
    int n = 0;
    while ((SPUSTAT & 0x0030u) != (mode << 4) && n < 100000) n++;
    return n < 100000;
}
// Going back to stop as soon as CHCR says a write is done drops its last
// halfwords, and SPUSTAT bit 10 does not cover it, hence the spin. See
// tests/psyqo/spudma.
static void spuWait(void) {
    int n = 0;
    while ((SPUSTAT & 0x0400u) && n < 100000) n++;
    for (n = 0; n < 20000; n++) __asm__ volatile("");
}
static int spuDma(uint32_t madr, uint32_t bcr, uint32_t chcr) {
    DMA_CTRL[DMA_SPU].MADR = madr;
    DMA_CTRL[DMA_SPU].BCR = bcr;
    DMA_CTRL[DMA_SPU].CHCR = chcr;
    int n = 0;
    while (n < LIMIT && (DMA_CTRL[DMA_SPU].CHCR & 0x01000000)) n++;
    if (n >= LIMIT) DMA_CTRL[DMA_SPU].CHCR = 0;
    return n < LIMIT;
}
static int s_spuOk;
// mode: 0 plain (request on, no pause), 1 pause nothing written,
//       2 MADR <- B, 3 BCR <- 1 block, 4 both,
//       5 cancel then restart, 6 cancel then restart with MADR and BCR of 4.
static void spuArm(int mode, const char *name) {
    ramsyscall_printf("STEP %s begin\n", name);
    SPUCNT = 0xc000;
    SPU_TCTRL = 0x0004;
    for (int i = 0; i < 16; i++) {
        s_sA[i] = 0xa0000000u | i;
        s_sB[i] = 0xb0000000u | i;
    }
    for (int i = 0; i < 32; i++) s_sFill[i] = 0x5a5a0000u | i;
    spuMode(0);
    SPU_ADDR = SPU_BASE >> 3;
    spuMode(2);
    s_spuOk = spuDma((uintptr_t)s_sFill, (8 << 16) | 4, 0x01000201);
    spuWait();
    spuMode(0);
    SPU_ADDR = SPU_BASE >> 3;
    if (mode == 0) {
        spuMode(2);
        s_spuOk &= spuDma((uintptr_t)s_sA, (4 << 16) | 4, 0x01000201);
    } else {
        DMA_CTRL[DMA_SPU].MADR = (uintptr_t)s_sA;
        DMA_CTRL[DMA_SPU].BCR = (4 << 16) | 4;
        DMA_CTRL[DMA_SPU].CHCR = 0x11000201;
        int i = 0;
        while (i < LIMIT && (DMA_CTRL[DMA_SPU].CHCR & 0x10000000)) i++;
        for (int k = 0; k < 2000; k++) __asm__ volatile("");
        uint32_t m1 = DMA_CTRL[DMA_SPU].MADR, b1 = DMA_CTRL[DMA_SPU].BCR, c1 = DMA_CTRL[DMA_SPU].CHCR;
        if (mode == 2 || mode == 4) DMA_CTRL[DMA_SPU].MADR = (uintptr_t)s_sB;
        if (mode == 3 || mode == 4) DMA_CTRL[DMA_SPU].BCR = (1 << 16) | 4;
        ramsyscall_printf("OBS %s paused MADR %08x BCR %08x CHCR %08x written MADR %08x BCR %08x A %08x B %08x\n", name,
                          m1, b1, c1, DMA_CTRL[DMA_SPU].MADR, DMA_CTRL[DMA_SPU].BCR,
                          (uint32_t)(uintptr_t)s_sA & 0xffffff, (uint32_t)(uintptr_t)s_sB & 0xffffff);
        if (mode >= 5) {
            DMA_CTRL[DMA_SPU].CHCR = 0x00000201;
            spuMode(2);
            checkHeld(DMA_SPU, m1, b1);
            ramsyscall_printf("OBS %s stopped MADR %08x BCR %08x CHCR %08x held %d\n", name, s_mStop, s_bStop, s_cStop, s_held);
            if (mode == 6) {
                DMA_CTRL[DMA_SPU].MADR = (uintptr_t)s_sB;
                DMA_CTRL[DMA_SPU].BCR = (1 << 16) | 4;
            }
            DMA_CTRL[DMA_SPU].CHCR = 0x01000201;
        } else {
            spuMode(2);
        }
        int n = 0;
        while (n < LIMIT && (DMA_CTRL[DMA_SPU].CHCR & 0x01000000)) n++;
        s_spuOk &= n < LIMIT;
        if (!s_spuOk) DMA_CTRL[DMA_SPU].CHCR = 0;
    }
    spuWait();
    ramsyscall_printf("OBS %s end %s MADR %08x BCR %08x CHCR %08x\n", name, s_spuOk ? "done" : "stuck",
                      DMA_CTRL[DMA_SPU].MADR, DMA_CTRL[DMA_SPU].BCR, DMA_CTRL[DMA_SPU].CHCR);
    spuMode(0);
    for (int i = 0; i < 32; i++) s_sOut[i] = 0;
    SPU_ADDR = SPU_BASE >> 3;
    uint32_t delay = SPU_DELAY;
    SPU_DELAY = (delay & 0xf0ffffffu) | 0x02000000u;
    spuMode(3);
    s_spuOk &= spuDma((uintptr_t)s_sOut, (8 << 16) | 4, 0x01000200);
    spuWait();
    spuMode(0);
    SPU_DELAY = delay;
    ramsyscall_printf("SPU %s", name);
    for (int i = 0; i < 32; i++) {
        uint32_t w = s_sOut[i];
        if ((w >> 16) == 0x5a5a) ramsyscall_printf(" f%d", w & 0xff);
        else if ((w >> 28) == 0xa) ramsyscall_printf(" A%d", w & 0xff);
        else if ((w >> 28) == 0xb) ramsyscall_printf(" B%d", w & 0xff);
        else ramsyscall_printf(" ?%08x", w);
    }
    ramsyscall_printf("\n");
}

// SPU RAM holds count words of src from index first, then the fill pattern.
static int spuMismatches(const uint32_t *src, int first, int count) {
    int bad = 0;
    for (int i = 0; i < 32; i++)
        if (s_sOut[i] != (i < count ? src[first + i] : s_sFill[i])) bad++;
    return bad;
}

static int s_interruptsWereEnabled;

)

CESTER_BEFORE_ALL(dma_rewrite2,
    s_interruptsWereEnabled = enterCriticalSection();
    DPCR |= 0x00090800;
)

CESTER_AFTER_ALL(dma_rewrite2,
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

// Positive controls.
CESTER_TEST(p8, dma_rewrite2, oneBlock(8, 1, "p8"); cester_assert_int_eq(8, s_dmaN);)
CESTER_TEST(s_plain, dma_rewrite2, spuArm(0, "s_plain"); cester_assert_int_eq(1, s_spuOk); cester_assert_int_eq(0, spuMismatches(s_sA, 0, 16));)
// GPU: CHCR rewritten between blocks.
CESTER_TEST(c_none, dma_rewrite2, chcrArm(0, "c_none"); cester_assert_int_eq(1, s_stepOk); cester_assert_int_eq(1, s_done);)
CESTER_TEST(c_same, dma_rewrite2, chcrArm(0x01000201, "c_same"); cester_assert_int_eq(1, s_stepOk); cester_assert_int_eq(1, s_done);)
CESTER_TEST(c_step, dma_rewrite2, chcrArm(0x01000203, "c_step"); cester_assert_int_eq(1, s_stepOk); cester_assert_int_eq(1, s_done);)
CESTER_TEST(c_dir, dma_rewrite2, chcrArm(0x01000200, "c_dir"); cester_assert_int_eq(1, s_stepOk); cester_assert_int_eq(1, s_done);)
CESTER_TEST(c_dirstep, dma_rewrite2, chcrArm(0x01000202, "c_dirstep"); cester_assert_int_eq(1, s_stepOk); cester_assert_int_eq(1, s_done);)
// SPU: MADR/BCR rewritten between blocks.
CESTER_TEST(s_pause, dma_rewrite2, spuArm(1, "s_pause"); cester_assert_int_eq(1, s_spuOk); cester_assert_int_eq(0, spuMismatches(s_sA, 4, 12));)
CESTER_TEST(s_madr, dma_rewrite2, spuArm(2, "s_madr"); cester_assert_int_eq(1, s_spuOk); cester_assert_int_eq(0, spuMismatches(s_sB, 0, 12));)
CESTER_TEST(s_bcr, dma_rewrite2, spuArm(3, "s_bcr"); cester_assert_int_eq(1, s_spuOk); cester_assert_int_eq(0, spuMismatches(s_sA, 4, 4));)
CESTER_TEST(s_both, dma_rewrite2, spuArm(4, "s_both"); cester_assert_int_eq(1, s_spuOk); cester_assert_int_eq(0, spuMismatches(s_sB, 0, 4));)
// Stopped between blocks, then started again.
CESTER_TEST(c_cancel, dma_rewrite2,
    chcrArm(0x00000201, "c_cancel");
    cester_assert_int_eq(1, s_stepOk);
    cester_assert_uint_eq(0x00000201, s_cStop);
    cester_assert_int_eq(1, s_held);
    cester_assert_int_eq(1, s_done);
    cester_assert_int_eq(0, s_bufChanged);
    cester_assert_int_eq(28, s_dmaN);
    cester_assert_uint_eq(((uint32_t)(uintptr_t)bufA & 0xffffff) + 32 * 4, s_mEnd & 0xffffff);
)
CESTER_TEST(s_cancel, dma_rewrite2,
    spuArm(5, "s_cancel");
    cester_assert_int_eq(1, s_spuOk);
    cester_assert_uint_eq(0x00000201, s_cStop);
    cester_assert_int_eq(1, s_held);
    cester_assert_int_eq(0, spuMismatches(s_sA, 4, 12));
)
CESTER_TEST(s_cancelnew, dma_rewrite2,
    spuArm(6, "s_cancelnew");
    cester_assert_int_eq(1, s_spuOk);
    cester_assert_uint_eq(0x00000201, s_cStop);
    cester_assert_int_eq(1, s_held);
    cester_assert_int_eq(0, spuMismatches(s_sB, 0, 4));
)
