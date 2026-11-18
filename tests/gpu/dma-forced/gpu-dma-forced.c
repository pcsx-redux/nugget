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

// GPU DMA (channel 2), sync mode 1, RAM to VRAM. Two questions about what a
// block forced with CHCR bit 28 (GP1(04h)=0, no DREQ) delivers to VRAM, and
// about words missing from the end of a transfer that leaves its VRAM
// rectangle short.
//
//   F/P arms: one block of N = 1, 2, 4, 8, 16 words into a 16x8 rectangle,
//     forced (F) or DREQ-paced with GP1(04h)=2 (P). The CPU then writes 64
//     filler words with GP1(04h)=1, polling GPUSTAT.25, so the rectangle
//     always completes; filler past its end decodes as GP0(00h). The report
//     is the source index of every DMA word that landed before the first
//     filler word. P arms are the positive control: all N must land.
//   T arms: 4 blocks of 8 into a 16x4 rectangle, block 0 forced, then
//     resumed with GP1(04h)=2. Then: nothing (t_none), 4 or 8 CPU filler
//     words (t_flush4, t_flush8), or a long wait (t_wait), before the
//     GP1(00h) that precedes the readback.
//   U arms: 3 paced blocks of 8 into the same 16x4 rectangle, no forced
//     block, with and without 8 filler words.
//   H arms: as T with blocks of 4 and 16 words.
//   S arms: one paced block of k words into a w x h rectangle, nothing after.
//
// On an SCPH-1000, 1001, 5501 and 7001 a forced block writes words 0, 2, 4...
// only, packed, at every size, and MADR still advances by the whole block. On
// the v2 GPUs (1001, 5501, 7001) CPU-to-VRAM data is written one complete
// rectangle row at a time and GP1(00h) discards a partial last row; the
// SCPH-1000 writes every word. GP1(10h) index 7 tells them apart: 2 on a v2
// GPU, the previous GPUREAD value on a v0 one. The f* arms assert the even-word
// pattern above; the t_*, u_*, h_* and s* arms assert how many words reached
// VRAM, with the v2 or the v0 count picked from that query.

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

static void tail(int forced, int mode, const char *name) { tailN(forced, 8, mode, name); }

static int s_interruptsWereEnabled;

// GP1(10h) index 4 first, so a v0 GPU's stale answer to index 7 is the
// draw area end and never 2.
static int s_v2;
static void probeVersion(void) {
    gpuSetup();
    GP1 = 0x10000004;
    (void)GP0;
    GP1 = 0x10000007;
    uint32_t v = GP0;
    s_v2 = v == 2;
    ramsyscall_printf("GPU-VERSION idx7=%08x v2=%d\n", v, s_v2);
}

// Words of the stream that reached VRAM: v2 writes whole rows, v0 every word.
static int expectN(int v2, int v0) { return s_v2 ? v2 : v0; }

)

CESTER_BEFORE_ALL(gpu_dma_forced,
    s_interruptsWereEnabled = enterCriticalSection();
    DPCR |= 0x00000800;
    probeVersion();
)

CESTER_AFTER_ALL(gpu_dma_forced,
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

// Positive controls: a DREQ-paced block lands whole, in order, then filler.
CESTER_TEST(p1, gpu_dma_forced, oneBlock(1, 1, "p1"); cester_assert_int_eq(1, s_dmaN); cester_assert_int_eq(1, s_ordered); cester_assert_int_eq(0, s_junk); cester_assert_int_eq(0, s_guardBad);)
CESTER_TEST(p2, gpu_dma_forced, oneBlock(2, 1, "p2"); cester_assert_int_eq(2, s_dmaN); cester_assert_int_eq(1, s_ordered); cester_assert_int_eq(0, s_junk);)
CESTER_TEST(p4, gpu_dma_forced, oneBlock(4, 1, "p4"); cester_assert_int_eq(4, s_dmaN); cester_assert_int_eq(1, s_ordered); cester_assert_int_eq(0, s_junk);)
CESTER_TEST(p8, gpu_dma_forced, oneBlock(8, 1, "p8"); cester_assert_int_eq(8, s_dmaN); cester_assert_int_eq(1, s_ordered); cester_assert_int_eq(0, s_junk);)
CESTER_TEST(p16, gpu_dma_forced, oneBlock(16, 1, "p16"); cester_assert_int_eq(16, s_dmaN); cester_assert_int_eq(1, s_ordered); cester_assert_int_eq(0, s_junk); cester_assert_int_eq(0, s_guardBad);)
// Forced block of N words: words 0, 2, 4... land, (N+1)/2 of them, then the filler.
CESTER_TEST(f1, gpu_dma_forced, oneBlock(1, 0, "f1"); cester_assert_int_eq(1, s_stepOk); cester_assert_int_eq(1, s_dmaN);
    cester_assert_int_eq(1, s_even); cester_assert_int_eq(1, s_fillAt); cester_assert_int_eq(0, s_junk);
    cester_assert_int_eq(1, s_done);)
CESTER_TEST(f2, gpu_dma_forced, oneBlock(2, 0, "f2"); cester_assert_int_eq(1, s_stepOk); cester_assert_int_eq(1, s_dmaN);
    cester_assert_int_eq(1, s_even); cester_assert_int_eq(1, s_fillAt); cester_assert_int_eq(0, s_junk);
    cester_assert_int_eq(1, s_done);)
CESTER_TEST(f4, gpu_dma_forced, oneBlock(4, 0, "f4"); cester_assert_int_eq(1, s_stepOk); cester_assert_int_eq(2, s_dmaN);
    cester_assert_int_eq(1, s_even); cester_assert_int_eq(2, s_fillAt); cester_assert_int_eq(0, s_junk);
    cester_assert_int_eq(1, s_done);)
CESTER_TEST(f8, gpu_dma_forced, oneBlock(8, 0, "f8"); cester_assert_int_eq(1, s_stepOk); cester_assert_int_eq(4, s_dmaN);
    cester_assert_int_eq(1, s_even); cester_assert_int_eq(4, s_fillAt); cester_assert_int_eq(0, s_junk);
    cester_assert_int_eq(1, s_done);)
CESTER_TEST(f16, gpu_dma_forced, oneBlock(16, 0, "f16"); cester_assert_int_eq(1, s_stepOk); cester_assert_int_eq(8, s_dmaN);
    cester_assert_int_eq(1, s_even); cester_assert_int_eq(8, s_fillAt); cester_assert_int_eq(0, s_junk);
    cester_assert_int_eq(1, s_done);)
CESTER_TEST(t_none, gpu_dma_forced, tail(1, 0, "t_none"); cester_assert_int_eq(1, s_stepOk); cester_assert_int_eq(1, s_done);
    cester_assert_int_eq(expectN(24, 28), s_dmaN); cester_assert_int_eq(-1, s_fillAt); cester_assert_int_eq(0, s_junk);)
CESTER_TEST(t_flush4, gpu_dma_forced, tail(1, 1, "t_flush4"); cester_assert_int_eq(1, s_stepOk); cester_assert_int_eq(1, s_done);
    cester_assert_int_eq(28, s_dmaN); cester_assert_int_eq(28, s_fillAt); cester_assert_int_eq(0, s_junk);)
CESTER_TEST(t_flush8, gpu_dma_forced, tail(1, 2, "t_flush8"); cester_assert_int_eq(1, s_stepOk); cester_assert_int_eq(1, s_done);
    cester_assert_int_eq(28, s_dmaN); cester_assert_int_eq(28, s_fillAt); cester_assert_int_eq(0, s_junk);)
CESTER_TEST(t_wait, gpu_dma_forced, tail(1, 3, "t_wait"); cester_assert_int_eq(1, s_stepOk); cester_assert_int_eq(1, s_done);
    cester_assert_int_eq(expectN(24, 28), s_dmaN); cester_assert_int_eq(-1, s_fillAt); cester_assert_int_eq(0, s_junk);)
CESTER_TEST(u_none, gpu_dma_forced, tail(0, 0, "u_none"); cester_assert_int_eq(1, s_done);
    cester_assert_int_eq(24, s_dmaN); cester_assert_int_eq(1, s_ordered); cester_assert_int_eq(-1, s_fillAt); cester_assert_int_eq(0, s_junk);)
CESTER_TEST(u_flush8, gpu_dma_forced, tail(0, 2, "u_flush8"); cester_assert_int_eq(1, s_done);
    cester_assert_int_eq(24, s_dmaN); cester_assert_int_eq(1, s_ordered); cester_assert_int_eq(24, s_fillAt); cester_assert_int_eq(0, s_junk);)
// Held tail against the forced block size: blocks of 4 and 16 words.
CESTER_TEST(h4_none, gpu_dma_forced, tailN(1, 4, 0, "h4_none"); cester_assert_int_eq(1, s_stepOk); cester_assert_int_eq(1, s_done);
    cester_assert_int_eq(expectN(24, 30), s_dmaN); cester_assert_int_eq(-1, s_fillAt); cester_assert_int_eq(0, s_junk);)
CESTER_TEST(h4_flush16, gpu_dma_forced, tailN(1, 4, 4, "h4_flush16"); cester_assert_int_eq(1, s_stepOk); cester_assert_int_eq(1, s_done);
    cester_assert_int_eq(30, s_dmaN); cester_assert_int_eq(30, s_fillAt); cester_assert_int_eq(0, s_junk);)
CESTER_TEST(h16_none, gpu_dma_forced, tailN(1, 16, 0, "h16_none"); cester_assert_int_eq(1, s_stepOk); cester_assert_int_eq(1, s_done);
    cester_assert_int_eq(24, s_dmaN); cester_assert_int_eq(-1, s_fillAt); cester_assert_int_eq(0, s_junk);)
CESTER_TEST(h16_flush16, gpu_dma_forced, tailN(1, 16, 4, "h16_flush16"); cester_assert_int_eq(1, s_stepOk); cester_assert_int_eq(1, s_done);
    cester_assert_int_eq(24, s_dmaN); cester_assert_int_eq(24, s_fillAt); cester_assert_int_eq(0, s_junk);)
// Partial last unit: row of the rect, or 8 words (16 pixels)?
CESTER_TEST(s16_k12, gpu_dma_forced, shortRect(16, 4, 12, "s16_k12"); cester_assert_int_eq(1, s_done);
    cester_assert_int_eq(expectN(8, 12), s_dmaN); cester_assert_int_eq(1, s_ordered); cester_assert_int_eq(0, s_junk);)
CESTER_TEST(s32_k12, gpu_dma_forced, shortRect(32, 2, 12, "s32_k12"); cester_assert_int_eq(1, s_done);
    cester_assert_int_eq(expectN(0, 12), s_dmaN); cester_assert_int_eq(1, s_ordered); cester_assert_int_eq(0, s_junk);)
CESTER_TEST(s32_k28, gpu_dma_forced, shortRect(32, 2, 28, "s32_k28"); cester_assert_int_eq(1, s_done);
    cester_assert_int_eq(expectN(16, 28), s_dmaN); cester_assert_int_eq(1, s_ordered); cester_assert_int_eq(0, s_junk);)
CESTER_TEST(s8_k6, gpu_dma_forced, shortRect(8, 8, 6, "s8_k6"); cester_assert_int_eq(1, s_done);
    cester_assert_int_eq(expectN(4, 6), s_dmaN); cester_assert_int_eq(1, s_ordered); cester_assert_int_eq(0, s_junk);)
CESTER_TEST(s8_k10, gpu_dma_forced, shortRect(8, 8, 10, "s8_k10"); cester_assert_int_eq(1, s_done);
    cester_assert_int_eq(expectN(8, 10), s_dmaN); cester_assert_int_eq(1, s_ordered); cester_assert_int_eq(0, s_junk);)
CESTER_TEST(s32_k32, gpu_dma_forced, shortRect(32, 2, 32, "s32_k32"); cester_assert_int_eq(1, s_done); cester_assert_int_eq(32, s_dmaN); cester_assert_int_eq(0, s_guardBad);)
