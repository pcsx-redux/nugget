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
 * GPUSTAT bits 25, 26 and 28 read as fast as the CPU can while the GPU draws:
 * runs of eight loads, about six cycles apart on average, with the start moved a little on
 * each repeat.
 * - Bit 26 between the primitives of a DMA2 linked list.
 * - Bit 25 against bit 28 with GP1(04h)=2.
 * - All three through a quad, sent at once or with its last vertex held back.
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

#include "common/hardware/counters.h"
#include "common/hardware/dma.h"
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
static int s_interruptsWereEnabled;
static int s_v0;

#define B25 (1u << 25)
#define B26 (1u << 26)
#define B28 (1u << 28)
#define MAXS 6144
static uint32_t s_buf[MAXS];
static uint32_t s_list[8192] __attribute__((aligned(16)));
static uint32_t s_cycles;

struct Seen {
    int falls26, rises25, rises26, rises28;
    int only28, only25, run;     // samples with one bit alone, the longest such stretch
    int start, end28, end26;     // sample of the first change, of the last rises
    uint32_t last;
};
struct ListArm { int kind, size, gap, minFalls, maxFalls, unfinished, only28, only25, run; };
static struct ListArm s_lists[] = {
    {0, 4, 0}, {0, 16, 0}, {0, 32, 0}, {1, 4, 0}, {1, 32, 0}, {2, 16, 0}, {3, 16, 0}, {4, 16, 0},
    {0, 4, 4}, {0, 4, 16}, {0, 4, 64}, {1, 32, 64},
};
#define LISTS ((int)(sizeof(s_lists) / sizeof(s_lists[0])))
struct CmpArm { int kind, size, dir, only28, only25, run, low28, unfinished; };
static struct CmpArm s_cmp[] = {
    {1, 8, 2}, {1, 32, 2}, {2, 32, 2}, {4, 8, 2}, {4, 32, 2}, {0, 32, 2}, {3, 32, 2}, {1, 32, 0},
};
#define CMPS ((int)(sizeof(s_cmp) / sizeof(s_cmp[0])))
struct QuadArm { int bad, bad1, at28, at26, slow28, slow26, slowBad; };
static struct QuadArm s_quad[4];
static const char *const s_kinds[5] = {"rect", "tri", "gouraud-tri", "fill", "quad"};

static void settle(void) {
    for (volatile int k = 0; k < 2000; k++);
}

static __attribute__((noinline)) void capture(uint32_t *p, int n) {
    uint32_t *end = p + n;
    uint16_t t = COUNTERS[2].value;
    __asm__ volatile(
        ".set push\n"
        ".set noreorder\n"
        "lui   $8, 0xbf80\n"
        "1:\n"
        "lw    $9, 0x1814($8)\n"
        "lw    $10, 0x1814($8)\n"
        "lw    $11, 0x1814($8)\n"
        "lw    $12, 0x1814($8)\n"
        "lw    $13, 0x1814($8)\n"
        "lw    $14, 0x1814($8)\n"
        "lw    $15, 0x1814($8)\n"
        "lw    $24, 0x1814($8)\n"
        "addiu %0, 32\n"
        "sw    $9, -32(%0)\n"
        "sw    $10, -28(%0)\n"
        "sw    $11, -24(%0)\n"
        "sw    $12, -20(%0)\n"
        "sw    $13, -16(%0)\n"
        "sw    $14, -12(%0)\n"
        "sw    $15, -8(%0)\n"
        "bne   %0, %1, 1b\n"
        "sw    $24, -4(%0)\n"
        ".set pop\n"
        : "+r"(p)
        : "r"(end)
        : "$8", "$9", "$10", "$11", "$12", "$13", "$14", "$15", "$24", "memory");
    s_cycles = (uint16_t)(COUNTERS[2].value - t);
}

// prev is the state before the first sample.
static void analyse(uint32_t prev, int n, struct Seen *r) {
    int run = 0;
    *r = (struct Seen){0};
    r->start = -1;
    for (int i = 0; i < n; i++) {
        uint32_t s = s_buf[i];
        uint32_t up = s & ~prev, down = prev & ~s;
        if ((up | down) & (B25 | B26 | B28) && r->start < 0) r->start = i;
        if (down & B26) r->falls26++;
        if (up & B25) r->rises25++;
        if (up & B26) r->rises26++, r->end26 = i;
        if (up & B28) r->rises28++, r->end28 = i;
        int a = !!(s & B25), b = !!(s & B28);
        if (b && !a) r->only28++;
        if (a && !b) r->only25++;
        run = a != b ? run + 1 : 0;
        if (run > r->run) r->run = run;
        prev = s;
    }
    r->last = prev;
}

// kind 0 rectangle, 1 flat triangle, 2 gouraud triangle, 3 fill, 4 flat quad
static int prim(uint32_t *p, int kind, int s) {
    uint32_t a = gpuXY(512, 0);
    uint32_t b = gpuXY(512 + s, 0);
    uint32_t c = gpuXY(512, s);
    switch (kind) {
        case 0: p[0] = 0x600000ff; p[1] = a; p[2] = gpuXY(s, s); return 3;
        case 1: p[0] = 0x200000ff; p[1] = a; p[2] = b; p[3] = c; return 4;
        case 2: p[0] = 0x300000ff; p[1] = a; p[2] = 0xff00; p[3] = b; p[4] = 0xff0000; p[5] = c; return 6;
        case 3: p[0] = 0x020000ff; p[1] = a; p[2] = gpuXY(s, s); return 3;
        default: p[0] = 0x280000ff; p[1] = a; p[2] = b; p[3] = c; p[4] = gpuXY(512 + s, s); return 5;
    }
}

static uint32_t *node(uint32_t *p, int n) {
    p[0] = (n << 24) | ((uintptr_t)(p + 1 + n) & 0xffffff);
    return p + 1 + n;
}

#define PRIMS 32
#define REPEATS 32
// PRIMS primitives, each in its own node, with `gap` empty nodes after each.
static void listArm(struct ListArm *a) {
    ramsyscall_printf("RUN list %s size %d gap %d\n", s_kinds[a->kind], a->size, a->gap);
    uint32_t *p = s_list;
    for (int i = 0; i < PRIMS; i++) {
        p = node(p, prim(p + 1, a->kind, a->size));
        for (int g = 0; g < a->gap; g++) p = node(p, 0);
    }
    p[0] = 0xffffff;
    a->minFalls = 10000;
    struct Seen r;
    for (int k = 0; k < REPEATS; k++) {
        gpuBasicSetup();
        GPU_STATUS = 0x04000002;
        gpuWaitIdle();
        settle();
        uint32_t before = GPU_STATUS;
        DPCR |= 0x800;
        DMA_CTRL[DMA_GPU].MADR = (uintptr_t)s_list & 0xffffff;
        DMA_CTRL[DMA_GPU].BCR = 0;
        DMA_CTRL[DMA_GPU].CHCR = 0x01000401;
        for (volatile int d = 0; d < (k & 7); d++);
        capture(s_buf, MAXS);
        uint32_t cyc = s_cycles;
        int done = !(DMA_CTRL[DMA_GPU].CHCR & 0x01000000);
        analyse(before, MAXS, &r);
        if (!done || !(r.last & B26)) a->unfinished++;
        if (r.falls26 < a->minFalls) a->minFalls = r.falls26;
        if (r.falls26 > a->maxFalls) a->maxFalls = r.falls26;
        a->only28 += r.only28;
        a->only25 += r.only25;
        if (r.run > a->run) a->run = r.run;
        if (k == 0) ramsyscall_printf("ONE cycles(16bit)=%d idle at sample %d rises28=%d\n", cyc, r.end26, r.rises28);
        gpuWaitIdle();
        for (unsigned g = 0; g < 1000000 && (DMA_CTRL[DMA_GPU].CHCR & 0x01000000); g++);
    }
    ramsyscall_printf("LIST %s size=%d gap=%d bit26 low periods %d..%d unfinished=%d only28=%d only25=%d run=%d\n",
                      s_kinds[a->kind], a->size, a->gap, a->minFalls, a->maxFalls, a->unfinished, a->only28, a->only25, a->run);
}

static void send(const uint32_t *p, int n) {
    for (int i = 0; i < n; i++) GPU_DATA = p[i];
}

#define COMMANDS 1000
static void cmpArm(struct CmpArm *a) {
    uint32_t p[12];
    struct Seen r;
    // A rectangle first, so that the command waits and bit 28 is seen rising.
    int n = prim(p, 0, 32);
    n += prim(p + n, a->kind, a->size);
    gpuBasicSetup();
    GPU_STATUS = 0x04000000 | a->dir;
    gpuWaitIdle();
    for (int i = 0; i < COMMANDS; i++) {
        send(p, n);
        for (volatile int d = 0; d < (i & 3); d++);
        capture(s_buf, 1024);
        analyse(0, 1024, &r);
        a->low28 += r.rises28 > 0 && !(s_buf[0] & B28);
        a->only28 += r.only28;
        a->only25 += r.only25;
        if (r.run > a->run) a->run = r.run;
        if (!(r.last & B26)) a->unfinished++;
        gpuWaitIdle();
    }
    ramsyscall_printf("CMP dir=%d %s size=%d only28=%d only25=%d run=%d saw28rise=%d unfinished=%d cycles/1024=%d\n", a->dir,
                      s_kinds[a->kind], a->size, a->only28, a->only25, a->run, a->low28, a->unfinished, s_cycles);
}

// type: 0 flat, 1 textured, 2 gouraud, 3 textured gouraud quad
static void quadArm(int type) {
    static const uint8_t cmd[4] = {0x28, 0x2c, 0x38, 0x3c};
    static const char *const names[4] = {"flat", "textured", "gouraud", "textured-gouraud"};
    struct QuadArm *q = &s_quad[type];
    struct Seen r;
    uint32_t p[12];
    int n = 0;
    ramsyscall_printf("RUN quad %s\n", names[type]);
    for (int v = 0; v < 4; v++) {
        if (v == 0) p[n++] = (cmd[type] << 24) | 0x808080;
        else if (type & 2) p[n++] = 0x404040 * v;
        p[n++] = gpuXY(512 + (v & 1 ? 64 : 0), v & 2 ? 64 : 0);
        if (type & 1) p[n++] = v == 1 ? 0x01080000 : 0;
    }
    int per = type == 3 ? 3 : type == 0 ? 1 : 2;
    gpuBasicSetup();
    GPU_STATUS = 0x04000002;
    for (int k = 0; k < REPEATS; k++) {
        gpuWaitIdle();
        send(p, n);
        for (volatile int d = 0; d < (k & 7); d++);
        capture(s_buf, 1024);
        analyse(0, 1024, &r);
        // One rise each, bit 28 first, and nothing falls again.
        if (r.rises25 != 1 || r.rises28 != 1 || r.rises26 != 1 || r.falls26 || r.end28 >= r.end26) q->bad++;
        q->at28 = r.end28;
        q->at26 = r.end26;
        if (k == 0) ramsyscall_printf("QUAD fast rises %d %d %d at28=%d at26=%d\n", r.rises25, r.rises26, r.rises28, r.end28, r.end26);

        gpuWaitIdle();
        send(p, n - per);
        for (volatile int d = 0; d < (k & 7); d++);
        capture(s_buf, 1024);
        for (int i = 0; i < 1024; i++) {
            if (s_buf[i] & (B25 | B26 | B28)) q->bad1++;
        }
        send(p + n - per, per);
        capture(s_buf, 1024);
        analyse(0, 1024, &r);
        if (r.rises25 != 1 || r.rises28 != 1 || r.rises26 != 1 || r.falls26 || r.end28 >= r.end26) q->slowBad++;
        q->slow28 = r.end28;
        q->slow26 = r.end26;
        if (k == 0) ramsyscall_printf("QUAD slow rises %d %d %d at28=%d at26=%d\n", r.rises25, r.rises26, r.rises28, r.end28, r.end26);
    }
    ramsyscall_printf("QUADS %s bad=%d wait-samples-set=%d slowbad=%d\n", names[type], q->bad, q->bad1, q->slowBad);
}
)

CESTER_BEFORE_ALL(readybits,
    s_interruptsWereEnabled = enterCriticalSection();
    IMASK = 0;
    GPU_STATUS = 0x00000000;
    for (volatile int k = 0; k < 40000; k++);
    s_v0 = (GPU_STATUS & 0x2000) == 0;
    ramsyscall_printf("GPUSTAT %08x v0=%d\n", GPU_STATUS, s_v0);

    COUNTERS[2].mode = 0;
    for (int k = 0; k < LISTS; k++) listArm(&s_lists[k]);
    for (int k = 0; k < CMPS; k++) cmpArm(&s_cmp[k]);
    for (int k = 0; k < 4; k++) quadArm(k);
)

CESTER_AFTER_ALL(readybits,
    GPU_STATUS = 0x00000000;
    GPU_STATUS = 0x09000000;
    GPU_STATUS = 0x08000000;
    GPU_STATUS = 0x03000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(everythingFinished, readybits,
    cester_assert_uint_eq(0, g_gpuTimeouts);
    for (int k = 0; k < LISTS; k++) cester_assert_int_eq(0, s_lists[k].unfinished);
    for (int k = 0; k < CMPS; k++) cester_assert_int_eq(0, s_cmp[k].unfinished);
)

// One low period for the whole list: bit 26 is not seen set between the
// primitives when each node follows the last one.
CESTER_MAYBE_TEST(bit26StaysLowThroughAList, readybits,
    for (int k = 0; k < 8; k++) {
        cester_assert_int_eq(1, s_lists[k].minFalls);
        cester_assert_int_eq(1, s_lists[k].maxFalls);
    }
)

// With empty nodes in between the GPU runs dry, and bit 26 is set each time.
CESTER_MAYBE_TEST(bit26RisesWhenTheGpuRunsDry, readybits,
    cester_assert_int_gt(s_lists[9].minFalls, PRIMS / 2);
    cester_assert_int_gt(s_lists[10].minFalls, PRIMS / 2);
    cester_assert_int_eq(PRIMS, s_lists[11].minFalls);
    cester_assert_int_eq(PRIMS, s_lists[11].maxFalls);
)

// With GP1(04h)=2 bit 25 is never set without bit 28, and is at most one
// sample behind it.
CESTER_MAYBE_TEST(bit25FollowsBit28, readybits,
    for (int k = 0; k < LISTS; k++) {
        cester_assert_int_eq(0, s_lists[k].only25);
        cester_assert_int_le(s_lists[k].run, 1);
    }
    for (int k = 0; k < CMPS - 1; k++) {
        cester_assert_int_eq(COMMANDS, s_cmp[k].low28);
        cester_assert_int_eq(0, s_cmp[k].only25);
        cester_assert_int_le(s_cmp[k].run, 1);
    }
)

// With GP1(04h)=0 bit 25 stays 0, so the comparison can see a difference.
CESTER_TEST(bitsDifferWithDmaOff, readybits,
    cester_assert_int_gt(s_cmp[CMPS - 1].only28, COMMANDS);
    cester_assert_int_eq(0, s_cmp[CMPS - 1].only25);
)

// Bits 25 and 28 rise once and bit 26 rises once, later. Nothing falls again.
CESTER_MAYBE_TEST(quadHasNoPulse, readybits,
    for (int k = 0; k < 4; k++) {
        cester_assert_int_eq(0, s_quad[k].bad);
        cester_assert_int_gt(s_quad[k].at28, 100);
        cester_assert_int_gt(s_quad[k].at26, s_quad[k].at28 + 100);
    }
)

// All three bits read 0 from the third vertex until the fourth is sent. By then
// the first half is drawn: the rest takes under three quarters of the time.
CESTER_MAYBE_TEST(quadWaitingForItsLastVertex, readybits,
    for (int k = 0; k < 4; k++) {
        cester_assert_int_eq(0, s_quad[k].bad1);
        cester_assert_int_eq(0, s_quad[k].slowBad);
        cester_assert_int_gt(s_quad[k].slow26, 0);
        cester_assert_int_lt(s_quad[k].slow26 * 4, s_quad[k].at26 * 3);
    }
)
