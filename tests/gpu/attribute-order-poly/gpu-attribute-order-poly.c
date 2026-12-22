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
 * Polygons and lines right after GP0(E1h) (semi-transparency mode), GP0(E2h)
 * (texture window), GP0(E3h), GP0(E4h) (drawing area) or GP0(E5h) (drawing
 * offset), with nothing in between: do they use the new setting? The same as
 * attribute-order, which has rectangles. 32 primitives alternate between two
 * values of one attribute. They are sent from the CPU and from a DMA list, with
 * the GPU idle and with the commands queued behind a large fill, and compared
 * with the same primitives drawn one by one, with a wait after each setting.
 * In a control run every second setting is left at the first value, which is
 * what a late setting would look like.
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
#define CELLS 32
#define CELL 16
#define OY 256
#define SHIFT 16  // the second GP0(E5h) moves the primitive down by this much
#define REPS 6
#define BACK 0x1084  // color of the background: 4, 4, 4
#define PIXELS (CELLS * CELL * 2 * CELL)

enum { E1, E2, E3, E4, E5, KINDS };
enum { FROM_LIST = 1, BUSY = 2, CONTROL = 4, ARMS = 8 };
enum { QUAD, TEXTURED, GOURAUD, LINE, SHADED_LINE, POLY_LINE, PRIMS };
static const char *const s_prims[PRIMS] = {"quad", "textured triangle", "gouraud triangle", "line", "gouraud line", "poly-line"};
static const uint8_t s_primWords[PRIMS] = {5, 7, 6, 3, 4, 5};
static const uint8_t s_sizes[] = {4, 8, 16};
#define NSIZES 3
#define RUNS (NSIZES * REPS)
typedef struct {
    int cells;   // primitives compared, both settings
    int wrongA;  // primitives with a wrong pixel, first setting
    int wrongB;  // and second setting
    int ready;   // bursts in which the GPU was idle before the first word
    int queued;  // and in which it was still busy after the last word
    int bursts;
} Result;
static Result s_result[PRIMS][KINDS][ARMS];
// What the slow reference looks like: pixels drawn and the color of the first one.
typedef struct {
    int drawn[2];
    uint16_t color[2];
    int odd;  // cells that are not like the first one with the same setting
} Reference;
static Reference s_reference[PRIMS][KINDS][NSIZES];
static uint32_t s_list[(CELLS + 2) * 9 + 8];
static uint32_t s_words[CELLS][8];
static uint16_t s_px[PIXELS];
static uint16_t s_ref[PIXELS];
static uint8_t s_bad[CELLS];
static int s_interruptsWereEnabled;
static int s_timeoutIsSeen;
static unsigned s_reads;

// The texture window does nothing to an untextured primitive, and the mode in
// GP0(E1h) nothing to one that has its own texture page.
static int applies(int prim, int kind) { return prim == TEXTURED ? kind != E1 : kind != E2; }

static void texture(void) {
    static uint16_t line[64];
    for (int i = 0; i < 64; i++) line[i] = 0x1000 | i;
    for (int y = 0; y < 2 * CELL; y++) gpuUpload(832, y, 64, 1, line, 0);
}

static uint32_t attribute(int kind, int second, int x, int size) {
    switch (kind) {
        case E1: return second ? 0xe1000420 : 0xe1000400;          // B+F, B/2+F/2
        case E2: return second ? 0xe2000000 | 2 | (2 << 10) : 0xe2000000;  // U bit 4 forced to 1
        case E3: return second ? 0xe3000000 | (x + size / 2) : 0xe3000000;
        case E4: return 0xe4000000 | (511 << 10) | (second ? x + size / 2 - 1 : 1023);
    }
    return second ? 0xe5000000 | (SHIFT << 11) : 0xe5000000;
}

static void primitive(uint32_t *o, int prim, int x, int size) {
    int e = size - 1;
    // The color is 8, 8, 8 in 15 bits.
    switch (prim) {
        case QUAD:
            o[0] = 0x2a404040; o[1] = gpuXY(x, OY); o[2] = gpuXY(x + size, OY); o[3] = gpuXY(x, OY + size); o[4] = gpuXY(x + size, OY + size);
            break;
        case TEXTURED:
            o[0] = 0x25808080; o[1] = gpuXY(x, OY); o[2] = 0; o[3] = gpuXY(x + size, OY); o[4] = size | (((2 << 7) | 13) << 16);
            o[5] = gpuXY(x, OY + size); o[6] = size << 8;
            break;
        case GOURAUD:
            o[0] = 0x32404040; o[1] = gpuXY(x, OY); o[2] = 0x404040; o[3] = gpuXY(x + size, OY); o[4] = 0x404040; o[5] = gpuXY(x, OY + size);
            break;
        case LINE:
            o[0] = 0x42404040; o[1] = gpuXY(x, OY); o[2] = gpuXY(x + e, OY + e);
            break;
        case SHADED_LINE:
            o[0] = 0x52404040; o[1] = gpuXY(x, OY); o[2] = 0x404040; o[3] = gpuXY(x + e, OY + e);
            break;
        case POLY_LINE:
            o[0] = 0x4a404040; o[1] = gpuXY(x, OY); o[2] = gpuXY(x + e, OY); o[3] = gpuXY(x + e, OY + e); o[4] = 0x55555555;
            break;
    }
}

static void defaults(void) {
    GPU_DATA = 0xe1000400;
    GPU_DATA = 0xe2000000;
    GPU_DATA = 0xe3000000;
    GPU_DATA = 0xe4000000 | (511 << 10) | 1023;
    GPU_DATA = 0xe5000000;
}

static void background(void) {
    gpuWaitIdle();
    GPU_DATA = 0x02202020;
    GPU_DATA = gpuXY(0, OY);
    GPU_DATA = gpuXY(CELLS * CELL, 2 * CELL);
    defaults();
    gpuWaitIdle();
}

static void readBack(uint16_t *to) {
    GPU_STATUS = 0x04000001;
    gpuWaitIdle();
    defaults();
    gpuRead(0, OY, CELLS * CELL, 2 * CELL, to);
    s_reads++;
}

static void reference(int prim, int kind, int sizeIndex) {
    Reference *ref = &s_reference[prim][kind][sizeIndex];
    int size = s_sizes[sizeIndex];
    background();
    for (int i = 0; i < CELLS; i++) {
        uint32_t w[8];
        primitive(w, prim, i * CELL, size);
        GPU_DATA = attribute(kind, i & 1, i * CELL, size);
        GPU_DATA = 0;
        gpuWaitIdle();
        for (volatile int d = 0; d < 20; d++);
        for (int j = 0; j < s_primWords[prim]; j++) GPU_DATA = w[j];
        gpuWaitIdle();
    }
    readBack(s_ref);
    for (int i = 0; i < CELLS; i++) {
        int differs = 0;
        int drawn = 0;
        uint16_t color = 0;
        for (int y = 0; y < 2 * CELL; y++) for (int x = 0; x < CELL; x++) {
            uint16_t px = s_ref[y * CELLS * CELL + i * CELL + x];
            if (px != BACK && !drawn++) color = px;
            differs |= px != s_ref[y * CELLS * CELL + (i & 1) * CELL + x];
        }
        if (i < 2) {
            ref->drawn[i] = drawn;
            ref->color[i] = color;
        }
        ref->odd += differs;
    }
}

static void __attribute__((noinline)) send(const uint32_t *w, int words) {
    __asm__ volatile(
        ".set push\n.set noreorder\n"
        "lw $8, 0(%0)\nlw $9, 4(%0)\nlw $10, 8(%0)\nlw $11, 12(%0)\naddiu %1, %1, -4\n"
        "sw $8, 0(%2)\nsw $9, 0(%2)\nsw $10, 0(%2)\nsw $11, 0(%2)\n"
        "1: blez %1, 2f\nlw $8, 16(%0)\naddiu %0, %0, 4\nsw $8, 0(%2)\nb 1b\naddiu %1, %1, -1\n"
        "2: nop\n.set pop\n"
        : "+r"(w), "+r"(words) : "r"(0x1f801810) : "$8", "$9", "$10", "$11", "memory");
}

static void run(int prim, int kind, int arm, int size, int rep) {
    Result *res = &s_result[prim][kind][arm];
    int words = 1 + s_primWords[prim];
    background();
    for (int i = 0; i < CELLS; i++) {
        s_words[i][0] = attribute(kind, (i & 1) && !(arm & CONTROL), i * CELL, size);
        primitive(s_words[i] + 1, prim, i * CELL, size);
    }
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
        for (int i = 0; i < CELLS; i++) {
            uint32_t *next = o + words + 1;
            o[0] = (words << 24) | (i == CELLS - 1 ? 0xffffff : (uintptr_t)next & 0xffffff);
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
        // Two primitives fit the FIFO, so they are written without a pause.
        for (int i = 0; i < CELLS; i += 2) {
            gpuWaitIdle();
            res->bursts++;
            res->ready += (GPU_STATUS & 0x04000000) != 0;
            if (arm & BUSY) {
                GPU_DATA = 0x02000000;
                GPU_DATA = 0;
                GPU_DATA = gpuXY(512, 240);
            }
            send(s_words[i], words);
            send(s_words[i + 1], words);
            res->queued += (GPU_STATUS & 0x04000000) == 0;
        }
    }
    readBack(s_px);
    for (int i = 0; i < CELLS; i++) s_bad[i] = 0;
    const uint32_t *a = (const uint32_t *)s_px;
    const uint32_t *b = (const uint32_t *)s_ref;
    for (int i = 0; i < PIXELS / 2; i++) if (a[i] != b[i]) s_bad[(i % (CELLS * CELL / 2)) / (CELL / 2)] = 1;
    for (int i = 0; i < CELLS; i++) {
        res->cells++;
        if (i & 1) res->wrongB += s_bad[i]; else res->wrongA += s_bad[i];
    }
}
)

CESTER_BEFORE_ALL(attribute_order_poly,
    s_interruptsWereEnabled = enterCriticalSection();
    DPCR |= 0x800;
    gpuBasicSetup();
    s_timeoutIsSeen = gpuTimeoutIsSeen();
    texture();
    for (int prim = 0; prim < PRIMS; prim++) for (int kind = 0; kind < KINDS; kind++) {
        if (!applies(prim, kind)) continue;
        for (int s = 0; s < NSIZES; s++) {
            reference(prim, kind, s);
            for (int arm = 0; arm < ARMS; arm++) for (int rep = 0; rep < REPS; rep++) run(prim, kind, arm, s_sizes[s], rep);
        }
        Reference *f = s_reference[prim][kind];
        ramsyscall_printf("REFERENCE %s E%dh: drawn %d/%d %d/%d %d/%d, color %04x/%04x, odd %d\n", s_prims[prim], kind + 1, f[0].drawn[0], f[0].drawn[1],
                          f[1].drawn[0], f[1].drawn[1], f[2].drawn[0], f[2].drawn[1], f[2].color[0], f[2].color[1], f[0].odd + f[1].odd + f[2].odd);
        for (int arm = 0; arm < ARMS; arm++) {
            Result *r = &s_result[prim][kind][arm];
            ramsyscall_printf("RESULT %s E%dh %s %s%s: %d, wrongA %d wrongB %d, bursts %d ready %d busy after %d\n", s_prims[prim], kind + 1,
                              (arm & FROM_LIST) ? "list" : "cpu", (arm & BUSY) ? "busy" : "idle", (arm & CONTROL) ? " CONTROL" : "",
                              r->cells, r->wrongA, r->wrongB, r->bursts, r->ready, r->queued);
        }
    }
)

CESTER_AFTER_ALL(attribute_order_poly,
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(noTimeouts, attribute_order_poly,
    cester_assert_int_eq(1, s_timeoutIsSeen);
    cester_assert_uint_eq(0, g_gpuTimeouts);
    cester_assert_uint_eq((24 * NSIZES * (1 + ARMS * REPS)), s_reads);
    cester_assert_uint_eq(s_reads, g_gpuReads);
)

// The primitives drawn one by one have the pixels and colors each setting asks for.
CESTER_TEST(referenceIsRight, attribute_order_poly,
    for (int prim = 0; prim < PRIMS; prim++) for (int kind = 0; kind < KINDS; kind++) for (int s = 0; s < NSIZES; s++) {
        if (!applies(prim, kind)) continue;
        Reference *f = &s_reference[prim][kind][s];
        int n = s_sizes[s];
        int lines = prim >= LINE;
        int full = prim == QUAD ? n * n : prim == POLY_LINE ? 2 * n - 1 : lines ? n : n * (n + 1) / 2;
        // Pixels in the left half.
        int left = prim == QUAD ? n * n / 2 : lines ? n / 2 : full - (n / 2) * (n / 2 + 1) / 2;
        int half = kind == E3 ? full - left : left;
        cester_assert_int_eq(0, f->odd);
        cester_assert_int_eq(full, f->drawn[0]);
        cester_assert_int_eq(kind == E3 || kind == E4 ? half : full, f->drawn[1]);
        if (prim == TEXTURED) {
            // The texels are 1000h + U.
            cester_assert_uint_eq(0x1000, f->color[0]);
            cester_assert_uint_eq(0x1000 + (kind == E2 ? 16 : kind == E3 ? n / 2 : 0), f->color[1]);
            continue;
        }
        cester_assert_uint_eq(0x18c6, f->color[0]);
        cester_assert_uint_eq(kind == E1 ? 0x318c : 0x18c6, f->color[1]);
    }
)

// No primitive is drawn with the setting before the last one.
CESTER_TEST(primitiveUsesTheNewSetting, attribute_order_poly,
    for (int prim = 0; prim < PRIMS; prim++) for (int kind = 0; kind < KINDS; kind++) for (int arm = 0; arm < CONTROL; arm++) {
        if (!applies(prim, kind)) continue;
        Result *r = &s_result[prim][kind][arm];
        cester_assert_int_eq(RUNS * CELLS, r->cells);
        cester_assert_int_eq(0, r->wrongA);
        cester_assert_int_eq(0, r->wrongB);
    }
)

// The comparison sees an old setting: with every second one left out, exactly
// the primitives after it are wrong.
CESTER_TEST(anOldSettingIsSeen, attribute_order_poly,
    for (int prim = 0; prim < PRIMS; prim++) for (int kind = 0; kind < KINDS; kind++) for (int arm = CONTROL; arm < ARMS; arm++) {
        if (!applies(prim, kind)) continue;
        Result *r = &s_result[prim][kind][arm];
        cester_assert_int_eq(0, r->wrongA);
        cester_assert_int_eq(RUNS * CELLS / 2, r->wrongB);
    }
)

// The GPU was idle before each burst, and behind the fill it was still busy
// when the last word had been written. Redux draws at once.
CESTER_MAYBE_TEST(idleAndBusyAsIntended, attribute_order_poly,
    for (int prim = 0; prim < PRIMS; prim++) for (int kind = 0; kind < KINDS; kind++) for (int arm = 0; arm < ARMS; arm++) {
        if (!applies(prim, kind)) continue;
        Result *r = &s_result[prim][kind][arm];
        cester_assert_int_eq((arm & FROM_LIST) ? RUNS : RUNS * CELLS / 2, r->bursts);
        cester_assert_int_eq(r->bursts, r->ready);
        if (arm & BUSY) cester_assert_int_eq(r->bursts, r->queued);
    }
)
