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

#pragma once

// GPU DMA (channel 2) harness shared by tests/gpu/dma-forced,
// tests/dma/rewrite2 and tests/dma/ram-edge: a numbered source pattern in bufA, a sentinel guard band
// around the target rectangle in VRAM, CPU filler words, and a readback walk
// that reports which source words landed where.

#include <stdint.h>

#include "common/hardware/dma.h"
#include "common/hardware/hwregs.h"
#include "common/syscalls/syscalls.h"

// clang-format off

#define GP0 (*(volatile uint32_t *)0x1f801810)
#define GP1 (*(volatile uint32_t *)0x1f801814)
#define LIMIT 400000
#define RX 64
#define RY 64
#define GX 48
#define GY 60
#define GW 48
#define GH 16
#define SENT 0x0e0eu
#define SENTW ((SENT << 16) | SENT)

// The source words. A forced block's outcome depends on where they sit in
// memory, so the start is fixed here and not left to the linker.
static uint32_t s_bufStore[68] __attribute__((aligned(16)));
static uint32_t *bufA = s_bufStore + 1;
static uint32_t rb[GW * GH / 2];
static int s_rw, s_rh;

static uint32_t xy(int x, int y) { return ((uint32_t)(uint16_t)y << 16) | (uint16_t)x; }

static void gpuSetup(void) {
    GP1 = 0x00000000;
    GP1 = 0x01000000;
    GP1 = 0x03000000;
    GP1 = 0x08000001;
    GP1 = 0x06c60260;
    GP1 = 0x07040010;
    GP0 = 0xe1000400;
    GP0 = 0xe3000000;
    GP0 = 0xe4000000 | (511 << 10) | 1023;
    GP0 = 0xe5000000;
    GP0 = 0xe6000000;
}

static int waitIdle(void) {
    int i = 0;
    while (i < LIMIT && (GP1 & 0x14000000) != 0x14000000) i++;
    return i < LIMIT;
}

static void fillPatterns(void) {
    for (int i = 0; i < 64; i++) bufA[i] = ((uint32_t)(0xa000 + 2 * i + 1) << 16) | (0xa000 + 2 * i);
}

// Filler word k: top byte 0, so past the rectangle it is a GP0(00h).
static uint32_t filler(int k) { return ((uint32_t)(k & 0xff) << 16) | (0xc000 | k); }

static void cpuFeed(int n) {
    GP1 = 0x04000001;
    for (int k = 0; k < n; k++) {
        int p = 0;
        while (p < LIMIT && !(GP1 & 0x02000000)) p++;
        GP0 = filler(k);
    }
}

static void fillGuard(void) {
    GP1 = 0x04000001;
    GP0 = 0xa0000000;
    GP0 = xy(GX, GY);
    GP0 = xy(GW, GH);
    for (int i = 0; i < GW * GH / 2; i++) {
        int p = 0;
        while (p < LIMIT && !(GP1 & 0x02000000)) p++;
        GP0 = SENTW;
    }
    waitIdle();
    GP1 = 0x04000000;
}

static int s_readOk;
static void readGuard(void) {
    GP1 = 0x00000000;
    GP1 = 0x01000000;
    GP1 = 0x04000000;
    waitIdle();
    GP0 = 0xc0000000;
    GP0 = xy(GX, GY);
    GP0 = xy(GW, GH);
    int i = 0;
    while (i < LIMIT && !(GP1 & 0x08000000)) i++;
    s_readOk = i < LIMIT;
    for (int w = 0; w < GW * GH / 2; w++) rb[w] = GP0;
}

static uint16_t px(int x, int y) {
    int idx = (y - GY) * GW + (x - GX);
    uint32_t w = rb[idx >> 1];
    return (idx & 1) ? (w >> 16) : (w & 0xffff);
}

static uint32_t rectWord(int k) {
    int p = 2 * k;
    int x = RX + p % s_rw, y = RY + p / s_rw;
    return ((uint32_t)px(x + 1, y) << 16) | px(x, y);
}

static int s_guardBad;
static void checkGuard(void) {
    s_guardBad = 0;
    for (int y = GY; y < GY + GH; y++)
        for (int x = GX; x < GX + GW; x++) {
            int in = x >= RX && x < RX + s_rw && y >= RY && y < RY + s_rh;
            if (!in && px(x, y) != SENT) s_guardBad++;
        }
}

// Walk the rectangle: DMA words (source index), then filler, then sentinel.
// s_dmaN = DMA words before anything else, s_ordered = they are 0..n-1 in
// order, s_odd8 = they are, in order, the ones at addresses with bit 2 set,
// s_fillAt = position of the first filler word (-1 none),
// s_fillN = filler words, s_sentN = sentinel words, s_junk = anything else.
static int s_dmaN, s_ordered, s_odd8, s_fillAt, s_fillN, s_sentN, s_junk;
static void walk(const char *name) {
    int words = s_rw * s_rh / 2;
    s_dmaN = 0;
    s_ordered = 1;
    s_odd8 = 1;
    int first = ((uintptr_t)bufA & 4) ? 0 : 1;
    s_fillAt = -1;
    s_fillN = s_sentN = s_junk = 0;
    ramsyscall_printf("IDX %s", name);
    for (int k = 0; k < words; k++) {
        uint32_t w = rectWord(k);
        uint32_t lo = w & 0xffff, hi = w >> 16;
        if (w == SENTW) {
            s_sentN++;
        } else if ((lo & 0xf000) == 0xa000 && !(lo & 1) && hi == lo + 1) {
            int idx = (lo - 0xa000) / 2;
            ramsyscall_printf(" %d", idx);
            if (s_fillN == 0 && s_sentN == 0) {
                if (idx != s_dmaN) s_ordered = 0;
                if (idx != first + 2 * s_dmaN) s_odd8 = 0;
                s_dmaN++;
            } else {
                s_junk++;
            }
        } else if ((lo & 0xf000) == 0xc000 && hi == ((lo & 0xfff) & 0xff)) {
            if (s_fillAt < 0) s_fillAt = k;
            ramsyscall_printf(" f%d", lo & 0xfff);
            s_fillN++;
        } else {
            ramsyscall_printf(" ?%08x", w);
            s_junk++;
        }
    }
    ramsyscall_printf("\n");
    checkGuard();
    ramsyscall_printf("RESULT %s dma %d ordered %d fillAt %d fill %d sent %d junk %d guardBad %d readOk %d\n", name,
                      s_dmaN, s_ordered, s_fillAt, s_fillN, s_sentN, s_junk, s_guardBad, s_readOk);
}

static int dmaBusy(void) { return (DMA_CTRL[DMA_GPU].CHCR & 0x01000000) != 0; }

static int s_done, s_stepOk;
static void start(int rw, int rh) {
    s_rw = rw;
    s_rh = rh;
    fillPatterns();
    gpuSetup();
    fillGuard();
    GP1 = 0x01000000;
    GP1 = 0x04000000;
    waitIdle();
    GP0 = 0xa0000000;
    GP0 = xy(RX, RY);
    GP0 = xy(rw, rh);
    DMA_CTRL[DMA_GPU].MADR = (uintptr_t)bufA;
}

static void waitDone(void) {
    int i = 0;
    while (i < LIMIT && dmaBusy()) i++;
    s_done = i < LIMIT;
    if (!s_done) DMA_CTRL[DMA_GPU].CHCR = 0;
}

static void endArm(const char *name) {
    ramsyscall_printf("OBS %s end %s MADR %08x BCR %08x CHCR %08x GPUSTAT %08x bufA %08x\n", name,
                      s_done ? "done" : "stuck", DMA_CTRL[DMA_GPU].MADR, DMA_CTRL[DMA_GPU].BCR,
                      DMA_CTRL[DMA_GPU].CHCR, GP1, (uint32_t)(uintptr_t)bufA & 0xffffff);
}

// One block of n words, forced (paced == 0) or DREQ-paced, then 64 filler.
static void oneBlock(int n, int paced, const char *name) {
    ramsyscall_printf("STEP %s begin\n", name);
    start(16, 8);
    DMA_CTRL[DMA_GPU].BCR = (1 << 16) | n;
    s_stepOk = 1;
    if (paced) {
        GP1 = 0x04000002;
        DMA_CTRL[DMA_GPU].CHCR = 0x01000201;
    } else {
        int w = 0;
        while (w < LIMIT && !(GP1 & 0x10000000)) w++;
        s_stepOk = w < LIMIT;
        DMA_CTRL[DMA_GPU].CHCR = 0x11000201;
    }
    waitDone();
    for (int i = 0; i < 2000; i++) __asm__ volatile("");
    endArm(name);
    cpuFeed(64);
    waitIdle();
    readGuard();
    walk(name);
    GP1 = 0x01000000;
    GP1 = 0;
}

// mode 0: nothing, 1: flush 4, 2: flush 8, 3: long wait, 4: flush 16.
// Blocks of bs words, 32 words in all, into the 16x4 rectangle.
static void tailN(int forced, int bs, int mode, const char *name) {
    ramsyscall_printf("STEP %s begin\n", name);
    start(16, 4);
    s_stepOk = 1;
    if (forced) {
        DMA_CTRL[DMA_GPU].BCR = ((32 / bs) << 16) | bs;
        int w = 0;
        while (w < LIMIT && !(GP1 & 0x10000000)) w++;
        DMA_CTRL[DMA_GPU].CHCR = 0x11000201;
        int i = 0;
        while (i < LIMIT && (DMA_CTRL[DMA_GPU].CHCR & 0x10000000)) i++;
        s_stepOk = w < LIMIT && i < LIMIT;
        for (i = 0; i < 2000; i++) __asm__ volatile("");
        ramsyscall_printf("OBS %s paused MADR %08x BCR %08x CHCR %08x\n", name, DMA_CTRL[DMA_GPU].MADR,
                          DMA_CTRL[DMA_GPU].BCR, DMA_CTRL[DMA_GPU].CHCR);
        GP1 = 0x04000002;
    } else {
        DMA_CTRL[DMA_GPU].BCR = (3 << 16) | 8;
        GP1 = 0x04000002;
        DMA_CTRL[DMA_GPU].CHCR = 0x01000201;
    }
    waitDone();
    for (int i = 0; i < 2000; i++) __asm__ volatile("");
    endArm(name);
    ramsyscall_printf("OBS %s pre gpustat %08x\n", name, GP1);
    if (mode == 1) cpuFeed(4);
    if (mode == 2) cpuFeed(8);
    if (mode == 4) cpuFeed(16);
    if (mode == 3) for (int i = 0; i < 2000000; i++) __asm__ volatile("");
    ramsyscall_printf("OBS %s post gpustat %08x\n", name, GP1);
    readGuard();
    walk(name);
    GP1 = 0x01000000;
    GP1 = 0;
}

// One paced block of k words into a w x h rect, nothing after it.
static void shortRect(int w, int h, int k, const char *name) {
    ramsyscall_printf("STEP %s begin\n", name);
    start(w, h);
    DMA_CTRL[DMA_GPU].BCR = (1 << 16) | k;
    GP1 = 0x04000002;
    DMA_CTRL[DMA_GPU].CHCR = 0x01000201;
    waitDone();
    for (int i = 0; i < 2000; i++) __asm__ volatile("");
    endArm(name);
    readGuard();
    walk(name);
    GP1 = 0x01000000;
    GP1 = 0;
}
