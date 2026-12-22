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
 * 8bit and 16bit accesses to GP0 and GP1.
 * - A read of GPUREAD takes a whole word of a GP0(C0h) transfer, whatever its
 *   size, and returns the byte or halfword at its address.
 * - A write sends the whole CPU register, shifted left by 8 bits per byte of
 *   address offset, as one word.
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
#include "common/hardware/counters.h"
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
static int s_interruptsWereEnabled;
static int s_v0;

static uint32_t s_rd[8][6];
static uint32_t s_st[8];
static uint32_t s_reg[7];
static uint32_t s_wr[16];
static uint16_t s_fill[4];
static uint16_t s_up[4];

#define LOAD(op, off) ({ uint32_t v_; __asm__ volatile(".set push\n.set noreorder\nlui $8, 0xbf80\n" op " %0, 0x1810+" #off "($8)\nnop\nnop\n.set pop" : "=r"(v_) : : "$8"); v_; })
#define STORE(op, off, v) __asm__ volatile(".set push\n.set noreorder\nlui $8, 0xbf80\n" op " %0, 0x1810+" #off "($8)\nnop\nnop\n.set pop" : : "r"(v) : "$8", "memory")

static void settle(void) {
    for (volatile int k = 0; k < 2000; k++);
}

static void openRead(void) {
    GPU_STATUS = 0x01000000;
    gpuWaitIdle();
    GPU_DATA = 0xc0000000;
    GPU_DATA = gpuXY(512, 16);
    GPU_DATA = gpuXY(12, 1);
    gpuWaitFor(0x08000000);
}

static void showRead(int k, const char *name) {
    // Bit 27 is 0 once all six words are taken.
    settle();
    s_st[k] = GPU_STATUS;
    ramsyscall_printf("READ %s %08x %08x %08x %08x %08x %08x stat=%08x\n", name, s_rd[k][0], s_rd[k][1], s_rd[k][2], s_rd[k][3],
                      s_rd[k][4], s_rd[k][5], s_st[k]);
}

static void pre(void) {
    GPU_STATUS = 0x00000000;
    GPU_STATUS = 0x04000001;
    GPU_STATUS = 0x08000001;
    GPU_STATUS = 0x03000001;
    GPU_DATA = 0xe100001f;
    GPU_DATA = 0xe3012345;
    settle();
}

static uint32_t idx3(void) {
    GPU_STATUS = 0x10000003;
    settle();
    return GPU_DATA & 0x7ffff;
}
)

CESTER_BEFORE_ALL(portwidth,
    s_interruptsWereEnabled = enterCriticalSection();
    IMASK = 0;
    GPU_STATUS = 0x00000000;
    for (volatile int k = 0; k < 40000; k++);
    s_v0 = (GPU_STATUS & 0x2000) == 0;
    ramsyscall_printf("GPUSTAT %08x v0=%d\n", GPU_STATUS, s_v0);

    gpuBasicSetup();
    uint16_t row[12];
    for (int i = 0; i < 12; i++) row[i] = 0x1080 + i * 0x0101;
    gpuUpload(512, 16, 12, 1, row, 0);
    #define R(k, i, op, off) s_rd[k][i] = LOAD(op, off)
    ramsyscall_printf("RUN reads\n");
    openRead();
    R(0, 0, "lw", 0); R(0, 1, "lw", 0); R(0, 2, "lw", 0); R(0, 3, "lw", 0); R(0, 4, "lw", 0); R(0, 5, "lw", 0);
    showRead(0, "lw x6");
    openRead();
    R(1, 0, "lhu", 0); R(1, 1, "lhu", 2); R(1, 2, "lw", 0); R(1, 3, "lhu", 0); R(1, 4, "lw", 0); R(1, 5, "lw", 0);
    showRead(1, "lhu0 lhu2 lw lhu0 lw lw");
    openRead();
    R(2, 0, "lhu", 2); R(2, 1, "lhu", 0); R(2, 2, "lw", 0); R(2, 3, "lhu", 2); R(2, 4, "lhu", 2); R(2, 5, "lw", 0);
    showRead(2, "lhu2 lhu0 lw lhu2 lhu2 lw");
    openRead();
    R(3, 0, "lbu", 0); R(3, 1, "lbu", 1); R(3, 2, "lbu", 2); R(3, 3, "lbu", 3); R(3, 4, "lw", 0); R(3, 5, "lw", 0);
    showRead(3, "lbu0 lbu1 lbu2 lbu3 lw lw");
    openRead();
    R(4, 0, "lbu", 0); R(4, 1, "lbu", 0); R(4, 2, "lw", 0); R(4, 3, "lw", 0);
    showRead(4, "lbu0 lbu0 lw lw (4 only)");
    GPU_STATUS = 0x01000000;
    gpuWaitIdle();
    GPU_DATA = 0xe3012345;
    settle();
    GPU_STATUS = 0x10000003;
    settle();
    R(5, 0, "lw", 0); R(5, 1, "lhu", 0); R(5, 2, "lhu", 2); R(5, 3, "lbu", 1); R(5, 4, "lbu", 2); R(5, 5, "lw", 0);
    showRead(5, "query lw lhu0 lhu2 lbu1 lbu2 lw");
    GPU_DATA = 0xe100001f;
    settle();
    s_reg[0] = LOAD("lw", 4); s_reg[1] = LOAD("lhu", 4); s_reg[2] = LOAD("lhu", 6);
    s_reg[3] = LOAD("lbu", 4); s_reg[4] = LOAD("lbu", 5); s_reg[5] = LOAD("lbu", 6); s_reg[6] = LOAD("lbu", 7);
    ramsyscall_printf("STAT lw %08x lhu %04x %04x lbu %02x %02x %02x %02x\n", s_reg[0], s_reg[1], s_reg[2], s_reg[3], s_reg[4],
                      s_reg[5], s_reg[6]);

    ramsyscall_printf("RUN writes\n");
    #define W(k, what, op, off, v, result) \
        pre(); STORE(op, off, v); settle(); s_wr[k] = result; \
        ramsyscall_printf("WRITE %s %s+%d(%08x) = %08x\n", what, op, off, v, s_wr[k])
    W(0, "stat none", "sw", 0, 0x00000000, GPU_STATUS);
    W(1, "stat gp1", "sw", 4, 0x08000002, GPU_STATUS);
    W(2, "stat gp1", "sh", 4, 0x08000002, GPU_STATUS);
    W(3, "stat gp1", "sh", 6, 0x55550300, GPU_STATUS);
    W(4, "stat gp1", "sb", 4, 0x08000002, GPU_STATUS);
    W(5, "stat gp1", "sb", 5, 0x55030000, GPU_STATUS);
    W(6, "stat gp1", "sb", 6, 0x55550300, GPU_STATUS);
    W(7, "stat gp1", "sb", 7, 0x55555503, GPU_STATUS);
    W(8, "idx3 none", "sw", 0, 0x00000000, idx3());
    W(9, "idx3 gp0", "sw", 0, 0xe3054321, idx3());
    W(10, "idx3 gp0", "sh", 0, 0xe3054321, idx3());
    W(11, "idx3 gp0", "sh", 2, 0x5555e305, idx3());
    W(12, "idx3 gp0", "sb", 0, 0xe3054321, idx3());
    W(13, "idx3 gp0", "sb", 1, 0x55e30543, idx3());
    W(14, "idx3 gp0", "sb", 2, 0x5555e305, idx3());
    W(15, "idx3 gp0", "sb", 3, 0x555555e3, idx3());
    gpuBasicSetup();
    gpuUpload(512, 32, 32, 2, 0, 0x1234);
    STORE("sh", 0, 0x020000f8);
    STORE("sh", 0, gpuXY(512, 32));
    STORE("sh", 0, gpuXY(16, 1));
    gpuWaitIdle();
    gpuRead(512, 32, 2, 1, s_fill);
    gpuRead(528, 32, 2, 1, s_fill + 2);
    ramsyscall_printf("FILL by sh: inside %04x outside %04x\n", s_fill[0], s_fill[2]);
    gpuUpload(512, 33, 4, 1, 0, 0x1234);
    GPU_DATA = 0xa0000000;
    GPU_DATA = gpuXY(512, 33);
    GPU_DATA = gpuXY(4, 1);
    STORE("sh", 0, 0x11112222);
    STORE("sh", 2, 0x33334444);
    gpuWaitIdle();
    gpuRead(512, 33, 4, 1, s_up);
    ramsyscall_printf("UPLOAD by sh+0(11112222) sh+2(33334444): %04x %04x %04x %04x\n", s_up[0], s_up[1], s_up[2], s_up[3]);
)

CESTER_AFTER_ALL(portwidth,
    GPU_STATUS = 0x00000000;
    GPU_STATUS = 0x09000000;
    GPU_STATUS = 0x08000000;
    GPU_STATUS = 0x03000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_MAYBE_TEST(noTimeouts, portwidth,
    cester_assert_uint_eq(0, g_gpuTimeouts);
    cester_assert_uint_eq(3, g_gpuReads);
)

CESTER_TEST(wordReads, portwidth,
    for (int i = 0; i < 6; i++) cester_assert_uint_eq((0x11811080 + i * 0x02020202), s_rd[0][i]);
    cester_assert_uint_eq(0, (s_st[0] & 0x08000000));
)

// Every read takes a whole word, whatever its size, and gets the bytes of that
// word that its address names.
CESTER_MAYBE_TEST(halfwordReadsTakeAWord, portwidth,
    static const uint32_t a[6] = {0x1080, 0x1383, 0x15851484, 0x1686, 0x19891888, 0x1b8b1a8a};
    static const uint32_t b[6] = {0x1181, 0x1282, 0x15851484, 0x1787, 0x1989, 0x1b8b1a8a};
    for (int i = 0; i < 6; i++) {
        cester_assert_uint_eq(a[i], s_rd[1][i]);
        cester_assert_uint_eq(b[i], s_rd[2][i]);
    }
    cester_assert_uint_eq(0, (s_st[1] & 0x08000000));
    cester_assert_uint_eq(0, (s_st[2] & 0x08000000));
)

CESTER_MAYBE_TEST(byteReadsTakeAWord, portwidth,
    static const uint32_t a[6] = {0x80, 0x12, 0x85, 0x17, 0x19891888, 0x1b8b1a8a};
    static const uint32_t b[4] = {0x80, 0x82, 0x15851484, 0x17871686};
    for (int i = 0; i < 6; i++) cester_assert_uint_eq(a[i], s_rd[3][i]);
    for (int i = 0; i < 4; i++) cester_assert_uint_eq(b[i], s_rd[4][i]);
    cester_assert_uint_eq(0, (s_st[3] & 0x08000000));
    // Four of the six words are taken here, so the transfer is still open.
    cester_assert_uint_eq(0x08000000, (s_st[4] & 0x08000000));
)

CESTER_MAYBE_TEST(narrowReadsOfALatchedRegister, portwidth,
    uint32_t w = s_rd[5][0];
    cester_assert_uint_eq(0x12345, (w & 0x7ffff));
    cester_assert_uint_eq((w & 0xffff), s_rd[5][1]);
    cester_assert_uint_eq((w >> 16), s_rd[5][2]);
    cester_assert_uint_eq(0x23, s_rd[5][3]);
    cester_assert_uint_eq(((w >> 16) & 0xff), s_rd[5][4]);
    cester_assert_uint_eq(w, s_rd[5][5]);
)

CESTER_TEST(narrowReadsOfGpustat, portwidth,
    // Bit 31 can change between two reads.
    uint32_t w = s_reg[0];
    cester_assert_uint_eq(0x1f, (w & 0xff));
    cester_assert_uint_eq((w & 0xffff), s_reg[1]);
    cester_assert_uint_eq(((w >> 16) & 0x7fff), (s_reg[2] & 0x7fff));
    cester_assert_uint_eq((w & 0xff), s_reg[3]);
    cester_assert_uint_eq(((w >> 8) & 0xff), s_reg[4]);
    cester_assert_uint_eq(((w >> 16) & 0xff), s_reg[5]);
    cester_assert_uint_eq(((w >> 24) & 0x7f), (s_reg[6] & 0x7f));
)

// GPUSTAT.17-18 is the mode, bit 23 the display. Before: mode 1, display off.
// GP1(00h) would leave mode 0 and the display off.
CESTER_MAYBE_TEST(narrowWritesToGp1, portwidth,
    static const uint32_t want[8] = {0x820000, 0x840000, 0x840000, 0x020000, 0x840000, 0x020000, 0x020000, 0x020000};
    for (int i = 0; i < 8; i++) cester_assert_uint_eq(want[i], (s_wr[i] & 0x860000));
)

CESTER_MAYBE_TEST(narrowWritesToGp0, portwidth,
    static const uint32_t want[8] = {0x12345, 0x54321, 0x54321, 0x50000, 0x54321, 0x54300, 0x50000, 0x00000};
    for (int i = 0; i < 8; i++) cester_assert_uint_eq(want[i], s_wr[8 + i]);
)

CESTER_MAYBE_TEST(halfwordWritesCountAsWords, portwidth,
    cester_assert_uint_eq(0x001f, s_fill[0]);
    cester_assert_uint_eq(0x1234, s_fill[2]);
    cester_assert_uint_eq(0x2222, s_up[0]);
    cester_assert_uint_eq(0x1111, s_up[1]);
    cester_assert_uint_eq(0x0000, s_up[2]);
    cester_assert_uint_eq(0x4444, s_up[3]);
)
