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
 * A 320x224 upload by DMA (sync mode 1, GP1(04h)=2) in 10h blocks of 8C0h
 * words, far more than the 16 words the GPU's FIFO holds. The DMA does not wait
 * inside a block. In Vblank the v2 GPU keeps up, and now and then some words
 * of an upload are wrong. The v0 GPU does not keep up, and neither does while
 * the picture is being displayed. Blocks of 10h words are the control. Every
 * wait is bounded: an upload that lost words never ends, and GP1(01h) clears it.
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

#include "common/hardware/dma.h"
#include "common/hardware/irq.h"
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
#define W 320
#define H 224
#define WORDS (W * H / 2)
#define OLD 0x2222

enum { SMALL_VBLANK, SMALL_DISPLAY, HUGE_VBLANK, HUGE_DISPLAY, ARMS };
static const char *const s_names[ARMS] = {"10h vblank", "10h display", "8C0h vblank", "8C0h display"};
static const uint8_t s_reps[ARMS] = {4, 4, 24, 8};
typedef struct {
    int dmaEnded;  // uploads whose CHCR bit 24 fell
    int vblanks;   // uploads that waited for a Vblank and saw it
    int linesMissed;  // uploads that waited for scanline 60 in vain
    int gpuEnded;  // uploads the GPU had finished when bit 26 was polled
    int whole;     // uploads read back without a wrong word
    int leastWrong;  // wrong words in the best and in the worst upload
    int mostWrong;
    int minLines;  // scanlines from start to CHCR bit 24 = 0
    int maxLines;
} Arm;
static Arm s_arm[ARMS];
static uint32_t s_src[WORDS];
static uint16_t s_buf[W * 2];
static int s_v0;
static int s_interruptsWereEnabled;
static int s_timeoutIsSeen;

static int waitVblank(void) {
    IREG = ~IRQ_VBLANK;
    for (int i = 0; i < 1000000; i++) {
        if (IREG & IRQ_VBLANK) return 1;
    }
    return 0;
}

static void run(int arm, int rep) {
    Arm *a = &s_arm[arm];
    int blockSize = arm >= HUGE_VBLANK ? 0x8c0 : 0x10;
    gpuUpload(0, 0, W, H, 0, OLD);
    for (int i = 0; i < WORDS; i++) s_src[i] = 0x80008000 | (((i >> 8) + rep) << 16) | ((i * 3 + rep) & 0x7fff);
    a->vblanks += waitVblank();
    COUNTERS[1].mode = 0x0100;  // scanlines
    if (arm & 1) {
        int polls = 0;
        while (COUNTERS[1].value < 60 && polls < 1000000) polls++;
        a->linesMissed += polls == 1000000;
    }
    // Other start points within the first two scanlines.
    for (volatile int d = 0; d < rep * 6; d++);
    GPU_STATUS = 0x04000002;
    GPU_DATA = 0xa0000000;
    GPU_DATA = gpuXY(0, 0);
    GPU_DATA = gpuXY(W, H);
    DMA_CTRL[DMA_GPU].MADR = (uintptr_t)s_src;
    DMA_CTRL[DMA_GPU].BCR = ((WORDS / blockSize) << 16) | blockSize;
    int start = COUNTERS[1].value;
    DMA_CTRL[DMA_GPU].CHCR = 0x01000201;
    int ended = 0;
    for (int i = 0; i < 1000000 && !ended; i++) ended = !(DMA_CTRL[DMA_GPU].CHCR & 0x01000000);
    int lines = COUNTERS[1].value - start;
    if (!ended) dmaStop(DMA_GPU);
    a->dmaEnded += ended;
    if (rep == 0 || lines < a->minLines) a->minLines = lines;
    if (rep == 0 || lines > a->maxLines) a->maxLines = lines;
    int idle = 0;
    for (int i = 0; i < 100000 && !idle; i++) idle = (GPU_STATUS & 0x04000000) != 0;
    a->gpuEnded += idle;
    if (!idle) GPU_STATUS = 0x01000000;
    GPU_STATUS = 0x04000001;
    int wrong = 0;
    int first = -1;
    for (int y = 0; y < H; y += 2) {
        gpuRead(0, y, W, 2, s_buf);
        for (int i = 0; i < W; i++) {
            if (((uint32_t *)s_buf)[i] == s_src[y * W / 2 + i]) continue;
            if (first < 0) first = y * W / 2 + i;
            wrong++;
        }
    }
    a->whole += wrong == 0;
    if (rep == 0 || wrong < a->leastWrong) a->leastWrong = wrong;
    if (wrong > a->mostWrong) a->mostWrong = wrong;
    if (wrong) ramsyscall_printf("%s rep %d: %d wrong words, first %d, idle %d\n", s_names[arm], rep, wrong, first, idle);
}
)

CESTER_BEFORE_ALL(hugeblock,
    s_interruptsWereEnabled = enterCriticalSection();
    DPCR |= 0x800;
    GPU_STATUS = 0x00000000;
    s_v0 = (GPU_STATUS & 0x2000) == 0;
    gpuBasicSetup();
    GPU_STATUS = 0x08000001;  // 320x240, NTSC
    GPU_STATUS = 0x06c60260;
    GPU_STATUS = 0x07040010;
    GPU_STATUS = 0x03000000;
    s_timeoutIsSeen = gpuTimeoutIsSeen();
    for (int arm = 0; arm < ARMS; arm++) {
        Arm *a = &s_arm[arm];
        ramsyscall_printf("RUN %s\n", s_names[arm]);
        for (int rep = 0; rep < s_reps[arm]; rep++) run(arm, rep);
        ramsyscall_printf("RESULT %s v0=%d: %d uploads, dma ended %d, gpu ended %d, whole %d, %d to %d wrong, %d to %d lines\n", s_names[arm],
                          s_v0, s_reps[arm], a->dmaEnded, a->gpuEnded, a->whole, a->leastWrong, a->mostWrong, a->minLines, a->maxLines);
    }
)

CESTER_AFTER_ALL(hugeblock,
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(noTimeouts, hugeblock,
    cester_assert_int_eq(1, s_timeoutIsSeen);
    cester_assert_uint_eq(0, g_gpuTimeouts);
    cester_assert_uint_eq((4 + 4 + 24 + 8) * H / 2, g_gpuReads);
    for (int arm = 0; arm < ARMS; arm++) {
        cester_assert_int_eq(s_reps[arm], s_arm[arm].vblanks);
        cester_assert_int_eq(0, s_arm[arm].linesMissed);
        cester_assert_int_eq(s_reps[arm], s_arm[arm].dmaEnded);
    }
)

CESTER_TEST(smallBlocksLoseNothing, hugeblock,
    for (int arm = SMALL_VBLANK; arm <= SMALL_DISPLAY; arm++) {
        cester_assert_int_eq(s_reps[arm], s_arm[arm].whole);
        cester_assert_int_eq(s_reps[arm], s_arm[arm].gpuEnded);
    }
)

// v2: every upload ends, most are whole, and some have a few dozen wrong words
// at most. v0: most of the words are lost, and the GPU waits for the rest.
CESTER_TEST(hugeBlocksInVblank, hugeblock,
    if (s_v0) {
        cester_assert_int_ge(s_arm[HUGE_VBLANK].leastWrong, WORDS / 2);
    } else {
        cester_assert_int_ge(s_arm[HUGE_VBLANK].whole, s_reps[HUGE_VBLANK] / 2);
        cester_assert_int_le(s_arm[HUGE_VBLANK].mostWrong, 1024);
    }
    cester_assert_int_eq(s_v0 ? 0 : s_reps[HUGE_VBLANK], s_arm[HUGE_VBLANK].gpuEnded);
)

// While the display is being read no GPU keeps up. Redux never loses a word.
CESTER_MAYBE_TEST(hugeBlocksWhileDisplaying, hugeblock,
    cester_assert_int_ge(s_arm[HUGE_DISPLAY].leastWrong, WORDS / 2);
    cester_assert_int_eq(0, s_arm[HUGE_DISPLAY].gpuEnded);
)
