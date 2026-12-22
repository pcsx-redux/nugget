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
 * The end of a DMA upload (GP0(A0h), sync mode 1, GP1(04h)=2). As soon as CHCR
 * bit 24 reads 0 the program goes on without any other wait: with a GP0(C0h) of
 * the last row, with GP1(04h)=0 and the same GP0(C0h), or with GP1(01h), which
 * throws away what is still queued. Then the whole rectangle is read back. Start
 * times differ from one upload to the next.
 * GP0 commands queue behind the image data and need no wait. The last block can
 * still be in the FIFO, so GP1(01h) needs one for GPUSTAT bit 26.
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
#define OX 0
#define OY 300
#define W 320
#define H 16
#define WORDS (W * H / 2)
#define REPS 200
#define OLD 0x2222

enum { READ, READ_DIR0, WAIT_RESET, RESET, CUT, MODES };
static const char *const s_names[MODES] = {"read", "dir0+read", "wait+reset", "reset", "cut"};
typedef struct {
    int finished;  // uploads whose CHCR bit 24 fell
    int rows;      // last rows that the queued GP0(C0h) delivered
    int badRow;    // wrong words in them
    int lost;      // wrong words in the whole rectangle, read later
    int cutShort;  // uploads with a wrong word
    int early;     // wrong words before the last block
} Arm;
static Arm s_arm[2][MODES];
static uint32_t s_src[WORDS];
static uint16_t s_buf[W * 8];
static int s_interruptsWereEnabled;
static int s_timeoutIsSeen;

static void startUpload(int blockSize) {
    GPU_STATUS = 0x04000002;
    GPU_DATA = 0xa0000000;
    GPU_DATA = gpuXY(OX, OY);
    GPU_DATA = gpuXY(W, H);
    DMA_CTRL[DMA_GPU].MADR = (uintptr_t)s_src;
    DMA_CTRL[DMA_GPU].BCR = ((WORDS / blockSize) << 16) | blockSize;
    DMA_CTRL[DMA_GPU].CHCR = 0x01000201;
}

static int waitChcr(void) {
    for (int i = 0; i < 1000000; i++) {
        if (!(DMA_CTRL[DMA_GPU].CHCR & 0x01000000)) return 1;
    }
    DMA_CTRL[DMA_GPU].CHCR = 0;
    return 0;
}

static void readLastRow(void) {
    GPU_DATA = 0xc0000000;
    GPU_DATA = gpuXY(OX, OY + H - 1);
    GPU_DATA = gpuXY(W, 1);
}

static void once(Arm *a, int mode, int blockSize, int rep) {
    gpuUpload(OX, OY, W, H, 0, OLD);
    for (int i = 0; i < WORDS; i++) s_src[i] = 0x80008000 | (((i * 5 + rep) & 0x7fff) << 16) | ((i * 3 + rep) & 0x7fff);
    for (volatile int d = 0; d < rep * 7; d++);
    startUpload(blockSize);
    if (mode == CUT) {
        // Half way through, so that the loss a GP1(01h) can cause is seen.
        for (int i = 0; i < 1000000 && (DMA_CTRL[DMA_GPU].BCR >> 16) > WORDS / blockSize / 2; i++);
        DMA_CTRL[DMA_GPU].CHCR = 0;
        GPU_STATUS = 0x01000000;
        a->finished++;
    } else {
        a->finished += waitChcr();
        if (mode == READ) {
            readLastRow();
        } else if (mode == READ_DIR0) {
            GPU_STATUS = 0x04000000;
            readLastRow();
        } else {
            if (mode == WAIT_RESET) gpuWaitFor(0x04000000);
            GPU_STATUS = 0x01000000;
        }
    }
    if (mode == READ || mode == READ_DIR0) {
        if (gpuWaitFor(0x08000000)) {
            for (int i = 0; i < W / 2; i++) a->badRow += GPU_DATA != s_src[WORDS - W / 2 + i];
            a->rows++;
        } else {
            GPU_STATUS = 0x01000000;
        }
    }
    GPU_STATUS = 0x04000001;
    int before = a->lost;
    for (int y = 0; y < H; y += 8) {
        gpuRead(OX, OY + y, W, 8, s_buf);
        for (int i = 0; i < W * 4; i++) {
            int word = y * W / 2 + i;
            if (((uint32_t *)s_buf)[i] == s_src[word]) continue;
            a->lost++;
            a->early += word < WORDS - blockSize;
        }
    }
    a->cutShort += a->lost != before;
}
)

CESTER_BEFORE_ALL(dmadone,
    s_interruptsWereEnabled = enterCriticalSection();
    DPCR |= 0x800;
    gpuBasicSetup();
    s_timeoutIsSeen = gpuTimeoutIsSeen();
    for (int b = 0; b < 2; b++) {
        for (int mode = 0; mode < MODES; mode++) {
            Arm *a = &s_arm[b][mode];
            int blockSize = 8 << b;
            ramsyscall_printf("RUN %s block %d\n", s_names[mode], blockSize);
            for (int rep = 0; rep < REPS; rep++) once(a, mode, blockSize, rep);
            ramsyscall_printf("RESULT %s block %d: finished %d rows %d badRow %d lost %d in %d uploads, %d before the last block\n", s_names[mode],
                              blockSize, a->finished, a->rows, a->badRow, a->lost, a->cutShort, a->early);
        }
    }
)

CESTER_AFTER_ALL(dmadone,
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(noTimeouts, dmadone,
    cester_assert_int_eq(1, s_timeoutIsSeen);
    cester_assert_uint_eq(0, g_gpuTimeouts);
    cester_assert_uint_eq((2 * MODES * REPS * H / 8), g_gpuReads);
)

// A GP0(C0h) sent right after the DMA is not dropped and reads the last row as
// uploaded.
CESTER_TEST(readRightAfterTheDma, dmadone,
    for (int b = 0; b < 2; b++) {
        for (int mode = READ; mode <= READ_DIR0; mode++) {
            cester_assert_int_eq(REPS, s_arm[b][mode].finished);
            cester_assert_int_eq(REPS, s_arm[b][mode].rows);
            cester_assert_int_eq(0, s_arm[b][mode].badRow);
            cester_assert_int_eq(0, s_arm[b][mode].lost);
        }
    }
)

// GP1(01h) loses nothing once GPUSTAT bit 26 is set. Without that wait it can
// lose words of the last block, in about 1 of 100 uploads on the v0 GPU. Half
// way through the upload it loses words every time. In Redux the DMA has ended before it can be cut.
CESTER_MAYBE_TEST(resetRightAfterTheDma, dmadone,
    for (int b = 0; b < 2; b++) {
        cester_assert_int_eq(REPS, s_arm[b][WAIT_RESET].finished);
        cester_assert_int_eq(0, s_arm[b][WAIT_RESET].lost);
        cester_assert_int_eq(REPS, s_arm[b][RESET].finished);
        cester_assert_int_eq(0, s_arm[b][RESET].early);
        cester_assert_int_eq(REPS, s_arm[b][CUT].cutShort);
    }
)
