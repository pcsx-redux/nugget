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
 * A textured rectangle right after GP0(E1h) (texture page), GP0(E2h) (texture
 * window), GP0(E3h), GP0(E4h) (drawing area) or GP0(E5h) (drawing offset), with
 * nothing in between: does it use the new setting? 32 rectangles alternate
 * between two values of one attribute, so each one drawn with the setting
 * before it shows. With and without a GP0(00h) in between, from the CPU and
 * from a DMA list, with the GPU idle and with the commands queued behind a
 * large fill. In a control run every second setting is left at the first value,
 * which is what a late setting would look like.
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
#define RECTS 32
#define CELL 16
#define OY 256
#define SHIFT 16  // the second GP0(E5h) moves the rectangle down by this much
#define REPS 6
#define PER_BURST 2

enum { E1, E2, E3, E4, E5, KINDS };
enum { WITH_NOP = 1, FROM_LIST = 2, BUSY = 4, CONTROL = 8, ARMS = 16 };
static const uint8_t s_sizes[] = {2, 8, 16};
#define NSIZES 3
typedef struct {
    int rects;   // rectangles compared, both settings
    int wrongA;  // rectangles with a wrong pixel, first setting
    int wrongB;  // and second setting
    int runs;
    int ready;   // runs or bursts in which the GPU was idle before the first word
    int queued;  // and in which it was still busy after the last word
    int bursts;
} Result;
static Result s_result[KINDS][ARMS];
static uint32_t s_list[(RECTS + 2) * 7 + 8];
static uint32_t s_words[RECTS][6];
static uint16_t s_px[RECTS * CELL * 8];
static uint8_t s_bad[RECTS];
static int s_interruptsWereEnabled;
static int s_timeoutIsSeen;
static unsigned s_reads;

static void textures(void) {
    static uint16_t line[256];
    for (int i = 0; i < 4; i++) line[i] = 0x3210 + i * 0x4444;
    for (int y = 0; y < CELL; y++) gpuUpload(640, y, 4, 1, line, 0);
    for (int i = 0; i < 8; i++) line[i] = 0x4140 + i * 0x0202;
    for (int y = 0; y < CELL; y++) gpuUpload(704, y, 8, 1, line, 0);
    for (int i = 0; i < 64; i++) line[i] = 0x1000 | i;
    for (int y = 0; y < CELL; y++) gpuUpload(832, y, 64, 1, line, 0);
    for (int i = 0; i < 256; i++) line[i] = 0x2000 | i;
    gpuUpload(0, 480, 256, 1, line, 0);
    for (int i = 0; i < 256; i++) line[i] = 0x3000 | i;
    gpuUpload(0, 481, 256, 1, line, 0);
}

static uint32_t attribute(int kind, int second, int x, int size) {
    switch (kind) {
        case E1: return second ? 0xe1000400 | (1 << 7) | 11 : 0xe1000400 | 10;
        // Window: U bit 4 forced to 1.
        case E2: return second ? 0xe2000000 | 2 | (2 << 10) : 0xe2000000;
        case E3: return second ? 0xe3000000 | (x + size / 2) : 0xe3000000;
        case E4: return 0xe4000000 | (511 << 10) | (second ? x + size / 2 - 1 : 1023);
    }
    return second ? 0xe5000000 | (SHIFT << 11) : 0xe5000000;
}

// Color of column c, row r (rows CELL and up: shifted copy) of a cell, 0 for
// the background.
static uint16_t expected(int kind, int second, int c, int r, int size) {
    int shifted = kind == E5 && second;
    if (shifted) r -= SHIFT;
    if (r < 0 || r >= size || c >= size) return 0;
    if (kind == E1) return second ? 0x3040 | c : 0x2000 | c;
    if (kind == E2 && second) return 0x1010 | c;
    if (kind == E3 && second && c < size / 2) return 0;
    if (kind == E4 && second && c >= size / 2) return 0;
    return 0x1000 | c;
}

static void defaults(void) {
    GPU_DATA = 0xe1000400 | (2 << 7) | 13;
    GPU_DATA = 0xe2000000;
    GPU_DATA = 0xe3000000;
    GPU_DATA = 0xe4000000 | (511 << 10) | 1023;
    GPU_DATA = 0xe5000000;
}

static void run(int kind, int arm, int size, int rep) {
    Result *res = &s_result[kind][arm];
    int words = 5 + (arm & WITH_NOP);
    GPU_DATA = 0x02000000;
    GPU_DATA = gpuXY(0, OY);
    GPU_DATA = gpuXY(RECTS * CELL, 2 * CELL);
    defaults();
    for (int i = 0; i < RECTS; i++) {
        uint32_t *o = s_words[i];
        int second = i & 1;
        *o++ = attribute(kind, second && !(arm & CONTROL), i * CELL, size);
        if (arm & WITH_NOP) *o++ = 0;
        *o++ = 0x65808080;
        *o++ = gpuXY(i * CELL, OY);
        *o++ = (480 + second) << 22;
        *o++ = gpuXY(size, size);
    }
    gpuWaitIdle();
    for (volatile int d = 0; d < rep * 5; d++);
    if (arm & FROM_LIST) {
        uint32_t *o = s_list;
        if (arm & BUSY) {
            o[0] = (3 << 24) | ((uintptr_t)(o + 4) & 0xffffff);
            o[1] = 0x02000000;
            o[2] = 0;
            o[3] = gpuXY(512, 240);
            o += 4;
        }
        for (int i = 0; i < RECTS; i++) {
            uint32_t *next = o + words + 1;
            o[0] = (words << 24) | (i == RECTS - 1 ? 0xffffff : (uintptr_t)next & 0xffffff);
            for (int w = 0; w < words; w++) o[w + 1] = s_words[i][w];
            o = next;
        }
        GPU_STATUS = 0x04000002;
        DMA_CTRL[DMA_GPU].MADR = (uintptr_t)s_list & 0xffffff;
        DMA_CTRL[DMA_GPU].BCR = 0;
        res->bursts++;
        res->ready += (GPU_STATUS & 0x04000000) != 0;
        DMA_CTRL[DMA_GPU].CHCR = 0x01000401;
        // The list outlasts these few instructions either way.
        res->queued += (DMA_CTRL[DMA_GPU].CHCR & 0x01000000) != 0;
        int polls = 0;
        while ((DMA_CTRL[DMA_GPU].CHCR & 0x01000000) && polls < 1000000) polls++;
        if (polls == 1000000) {
            DMA_CTRL[DMA_GPU].CHCR = 0;
            g_gpuTimeouts++;
        }
    } else {
        // Two rectangles fit the FIFO, so they are written without a pause.
        for (int i = 0; i < RECTS; i += PER_BURST) {
            gpuWaitIdle();
            res->bursts++;
            res->ready += (GPU_STATUS & 0x04000000) != 0;
            if (arm & BUSY) {
                GPU_DATA = 0x02000000;
                GPU_DATA = 0;
                GPU_DATA = gpuXY(512, 240);
            }
            uint32_t *a = s_words[i];
            uint32_t *b = s_words[i + 1];
            if (words == 5) {
                __asm__ volatile(
                    "lw $8, 0(%0)\nlw $9, 4(%0)\nlw $10, 8(%0)\nlw $11, 12(%0)\nlw $12, 16(%0)\nnop\n"
                    "sw $8, 0(%2)\nsw $9, 0(%2)\nsw $10, 0(%2)\nsw $11, 0(%2)\nsw $12, 0(%2)\n"
                    "lw $8, 0(%1)\nlw $9, 4(%1)\nlw $10, 8(%1)\nlw $11, 12(%1)\nlw $12, 16(%1)\nnop\n"
                    "sw $8, 0(%2)\nsw $9, 0(%2)\nsw $10, 0(%2)\nsw $11, 0(%2)\nsw $12, 0(%2)\n"
                    : : "r"(a), "r"(b), "r"(0x1f801810) : "$8", "$9", "$10", "$11", "$12", "memory");
            } else {
                for (int w = 0; w < words; w++) GPU_DATA = a[w];
                for (int w = 0; w < words; w++) GPU_DATA = b[w];
            }
            res->queued += (GPU_STATUS & 0x04000000) == 0;
        }
    }
    GPU_STATUS = 0x04000001;
    gpuWaitIdle();
    defaults();
    for (int i = 0; i < RECTS; i++) s_bad[i] = 0;
    for (int y = 0; y < 2 * CELL; y += 8) {
        gpuRead(0, OY + y, RECTS * CELL, 8, s_px);
        s_reads++;
        for (int r = 0; r < 8; r++) {
            for (int x = 0; x < RECTS * CELL; x++) {
                int i = x / CELL;
                if (s_px[r * RECTS * CELL + x] != expected(kind, i & 1, x % CELL, y + r, size)) s_bad[i] = 1;
            }
        }
    }
    for (int i = 0; i < RECTS; i++) {
        res->rects++;
        if (i & 1) res->wrongB += s_bad[i]; else res->wrongA += s_bad[i];
    }
    res->runs++;
}

#define RUNS (NSIZES * REPS)
)

CESTER_BEFORE_ALL(attribute_order,
    s_interruptsWereEnabled = enterCriticalSection();
    DPCR |= 0x800;
    gpuBasicSetup();
    s_timeoutIsSeen = gpuTimeoutIsSeen();
    textures();
    for (int kind = 0; kind < KINDS; kind++) {
        for (int arm = 0; arm < ARMS; arm++) {
            Result *r = &s_result[kind][arm];
            for (int s = 0; s < NSIZES; s++)
                for (int rep = 0; rep < REPS; rep++) run(kind, arm, s_sizes[s], rep);
            ramsyscall_printf("RESULT E%dh nop %d %s %s%s: rects %d wrongA %d wrongB %d, bursts %d ready %d busy after %d\n", kind + 1,
                              arm & 1, (arm & FROM_LIST) ? "list" : "cpu", (arm & BUSY) ? "busy" : "idle",
                              (arm & CONTROL) ? " CONTROL" : "", r->rects, r->wrongA, r->wrongB, r->bursts, r->ready, r->queued);
        }
    }
)

CESTER_AFTER_ALL(attribute_order,
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(noTimeouts, attribute_order,
    cester_assert_int_eq(1, s_timeoutIsSeen);
    cester_assert_uint_eq(0, g_gpuTimeouts);
    cester_assert_uint_eq((KINDS * ARMS * RUNS * 4), s_reads);
    cester_assert_uint_eq(s_reads, g_gpuReads);
)

// No rectangle is drawn with the setting before the last one, with or without
// a GP0(00h) in between.
CESTER_TEST(rectangleUsesTheNewSetting, attribute_order,
    for (int kind = 0; kind < KINDS; kind++) {
        for (int arm = 0; arm < CONTROL; arm++) {
            Result *r = &s_result[kind][arm];
            cester_assert_int_eq(RUNS * RECTS, r->rects);
            cester_assert_int_eq(0, r->wrongA);
            cester_assert_int_eq(0, r->wrongB);
        }
    }
)

// The comparison sees an old setting: with every second one left out, exactly
// the rectangles after it are wrong.
CESTER_TEST(anOldSettingIsSeen, attribute_order,
    for (int kind = 0; kind < KINDS; kind++) {
        for (int arm = CONTROL; arm < ARMS; arm++) {
            Result *r = &s_result[kind][arm];
            cester_assert_int_eq(0, r->wrongA);
            cester_assert_int_eq(RUNS * RECTS / 2, r->wrongB);
        }
    }
)

// The GPU was idle before each burst, and behind the fill it was still busy
// when the last word had been written. Redux draws at once.
CESTER_MAYBE_TEST(idleAndBusyAsIntended, attribute_order,
    for (int kind = 0; kind < KINDS; kind++) {
        for (int arm = 0; arm < ARMS; arm++) {
            Result *r = &s_result[kind][arm];
            cester_assert_int_eq((arm & FROM_LIST) ? RUNS : RUNS * RECTS / PER_BURST, r->bursts);
            cester_assert_int_eq(r->bursts, r->ready);
            if (arm & BUSY) cester_assert_int_eq(r->bursts, r->queued);
        }
    }
)
