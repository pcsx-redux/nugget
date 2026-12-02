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
// GPUREAD (GP0 read port) between transfers. A VRAM read (GP0(C0h)) and a
// GP1(10h) query both load GPUREAD; these arms ask what loads it, and what
// clears it, once nothing is pending:
//   r_end:    words read past the end of a C0h transfer.
//   r_reset:  after r_end, GP1(00h); after that, GP1(01h).
//   q_reset:  GP1(10h) index 4 answered, then GP1(00h); then GP1(01h).
//   a_after:  after r_end, a complete GP0(A0h) upload of other words.
//   q_after_r and r_after_q: a query then a read past the end, and the reverse.
//   end_sizes: reads past the end of C0h transfers of 13 shapes.
// On an SCPH-1000, 1001, 5501 and 7001: reads past the end of a transfer of
// two words or more return its FIRST word; GP1(00h), (01h), (02h) and a GP0(A0h)
// upload leave GPUREAD unchanged, and so does an unanswered GP1(10h) index.
#include <stdint.h>

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "common/hardware/hwregs.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(

#define GP0 (*(volatile uint32_t *)0x1f801810)
#define GP1 (*(volatile uint32_t *)0x1f801814)
#define LIMIT 2000000

#define VX 512
#define VY 256
#define PA 0x56781234u
#define PB 0xdef09abcu
#define QA 0xcafef00du
#define QB 0x0badbeefu
#define DRAWEND ((200u << 10) | 300u)

static int s_ok, s_bad, s_m0, s_m1;

static uint32_t xy(int x, int y) { return ((uint32_t)(uint16_t)y << 16) | (uint16_t)x; }

static void waitIdle(void) {
    int i = 0;
    while (i < LIMIT && (GP1 & 0x14000000) != 0x14000000) i++;
    if (i >= LIMIT) s_ok = 0;
}

static void spin(int n) {
    for (int i = 0; i < n; i++) __asm__ volatile("");
}

static void reset(void) {
    GP1 = 0x00000000;
    spin(20000);
    GP1 = 0x01000000;
    GP1 = 0x04000000;
    waitIdle();
}

static void upload(uint32_t a, uint32_t b) {
    waitIdle();
    GP0 = 0xa0000000;
    GP0 = xy(VX, VY);
    GP0 = xy(4, 1);
    GP0 = a;
    GP0 = b;
    waitIdle();
}

// C0h of the 4x1 rect: 2 words, then `extra` reads past the end.
static void readRect(uint32_t *out, int extra) {
    waitIdle();
    GP0 = 0xc0000000;
    GP0 = xy(VX, VY);
    GP0 = xy(4, 1);
    int i = 0;
    while (i < LIMIT && !(GP1 & 0x08000000)) i++;
    if (i >= LIMIT) s_ok = 0;
    out[0] = GP0;
    out[1] = GP0;
    spin(2000);
    for (int k = 0; k < extra; k++) out[2 + k] = GP0;
}

static uint32_t query(int idx) {
    GP1 = 0x10000000 | idx;
    spin(200);
    return GP0;
}

#define NX 600
#define NY 300
static uint32_t pat(int k) { return ((uint32_t)(0xb000 + k) << 16) | (0xa000 + k); }

// Upload a w x h rect of pat(k), read it back with C0h, print every word and
// two reads past the end, and which source word each past read matches.
static void endArm(int w, int h) {
    int n = (w * h + 1) / 2;
    waitIdle();
    GP1 = 0x04000001;
    GP0 = 0xa0000000;
    GP0 = xy(NX, NY);
    GP0 = xy(w, h);
    for (int k = 0; k < n; k++) {
        int p = 0;
        while (p < LIMIT && !(GP1 & 0x02000000)) p++;
        GP0 = pat(k);
    }
    GP1 = 0x04000000;
    waitIdle();
    GP0 = 0xc0000000;
    GP0 = xy(NX, NY);
    GP0 = xy(w, h);
    int i = 0;
    while (i < LIMIT && !(GP1 & 0x08000000)) i++;
    if (i >= LIMIT) s_ok = 0;
    uint32_t r[34];
    for (int k = 0; k < n; k++) r[k] = GP0;
    spin(2000);
    uint32_t p0 = GP0, p1 = GP0;
    int m0 = -1, m1 = -1, bad = 0;
    for (int k = 0; k < n; k++) {
        if (r[k] != pat(k) && !((w * h) & 1 && k == n - 1)) bad++;
        if (p0 == r[k] && m0 < 0) m0 = k;
        if (p1 == r[k] && m1 < 0) m1 = k;
    }
    ramsyscall_printf("OBS end w=%d h=%d n=%d bad=%d past %08x %08x match %d %d last %08x\n", w, h, n, bad, p0, p1, m0, m1, r[n - 1]);
    s_bad = bad;
    s_m0 = m0;
    s_m1 = m1;
}

)

CESTER_BEFORE_EACH(gpuread_latch, testname, testindex,
    s_ok = 1;
    reset();
    GP0 = 0xe1000400;
    GP0 = 0xe3000000;
    GP0 = 0xe4000000 | DRAWEND;
    GP0 = 0xe5000000;
    GP0 = 0xe6000000;
    upload(PA, PB);
)

CESTER_TEST(r_end, gpuread_latch,
    uint32_t r[5];
    readRect(r, 3);
    ramsyscall_printf("OBS r_end words %08x %08x past %08x %08x %08x\n", r[0], r[1], r[2], r[3], r[4]);
    cester_assert_int_eq(1, s_ok);
    cester_assert_uint_eq(PA, r[0]);
    cester_assert_uint_eq(PB, r[1]);
    cester_assert_uint_eq(PA, r[2]);
    cester_assert_uint_eq(PA, r[3]);
    cester_assert_uint_eq(PA, r[4]);
)

CESTER_TEST(r_reset, gpuread_latch,
    uint32_t r[3];
    readRect(r, 1);
    GP1 = 0x00000000;
    spin(20000);
    uint32_t a0 = GP0, a1 = GP0;
    GP1 = 0x01000000;
    spin(2000);
    uint32_t b0 = GP0;
    ramsyscall_printf("OBS r_reset past %08x gp1_00 %08x %08x gp1_01 %08x\n", r[2], a0, a1, b0);
    cester_assert_int_eq(1, s_ok);
    cester_assert_uint_eq(PA, a0);
    cester_assert_uint_eq(PA, a1);
    cester_assert_uint_eq(PA, b0);
)

CESTER_TEST(r_ack, gpuread_latch,
    uint32_t r[3];
    readRect(r, 1);
    GP1 = 0x01000000;
    spin(2000);
    uint32_t b0 = GP0;
    GP1 = 0x02000000;
    spin(2000);
    uint32_t c0 = GP0;
    ramsyscall_printf("OBS r_ack past %08x gp1_01 %08x gp1_02 %08x\n", r[2], b0, c0);
    cester_assert_int_eq(1, s_ok);
    cester_assert_uint_eq(PA, b0);
    cester_assert_uint_eq(PA, c0);
)

CESTER_TEST(q_reset, gpuread_latch,
    uint32_t q = query(4);
    uint32_t q2 = GP0;
    GP1 = 0x00000000;
    spin(20000);
    uint32_t a0 = GP0;
    GP1 = 0x01000000;
    spin(2000);
    uint32_t b0 = GP0;
    uint32_t qa = query(4);
    ramsyscall_printf("OBS q_reset idx4 %08x again %08x gp1_00 %08x gp1_01 %08x idx4_after %08x\n", q, q2, a0, b0, qa);
    cester_assert_int_eq(1, s_ok);
    cester_assert_uint_eq(DRAWEND, q);
    cester_assert_uint_eq(DRAWEND, q2);
    cester_assert_uint_eq(DRAWEND, a0);
    cester_assert_uint_eq(DRAWEND, b0);
    cester_assert_uint_eq(0, qa);
)

CESTER_TEST(a_after, gpuread_latch,
    uint32_t r[3];
    readRect(r, 1);
    upload(QA, QB);
    uint32_t a0 = GP0;
    uint32_t v[2];
    readRect(v, 0);
    ramsyscall_printf("OBS a_after past %08x after_a0 %08x vram %08x %08x\n", r[2], a0, v[0], v[1]);
    cester_assert_int_eq(1, s_ok);
    cester_assert_uint_eq(PA, a0);
    cester_assert_uint_eq(QA, v[0]);
    cester_assert_uint_eq(QB, v[1]);
)

// On silicon the query keeps the high bits of the previous GPUREAD value
// (19-31 on an SCPH-1000, 20-31 on 1001/5501/7001): idx4 reads 567b212ch or
// 5673212ch here.
CESTER_MAYBE_TEST(q_after_r, gpuread_latch,
    uint32_t r[3];
    readRect(r, 1);
    uint32_t q = query(4);
    uint32_t q2 = GP0;
    ramsyscall_printf("OBS q_after_r past %08x idx4 %08x again %08x\n", r[2], q, q2);
    cester_assert_int_eq(1, s_ok);
    cester_assert_uint_eq(DRAWEND, (q & 0x7ffff));
    cester_assert_uint_eq(0x56700000, (q & 0xfff00000));
)

CESTER_TEST(r_after_q, gpuread_latch,
    uint32_t q = query(4);
    uint32_t r[4];
    readRect(r, 2);
    ramsyscall_printf("OBS r_after_q idx4 %08x words %08x %08x past %08x %08x\n", q, r[0], r[1], r[2], r[3]);
    cester_assert_int_eq(1, s_ok);
    cester_assert_uint_eq(PA, r[0]);
    cester_assert_uint_eq(PB, r[1]);
    cester_assert_uint_eq(PA, r[2]);
    cester_assert_uint_eq(PA, r[3]);
)

CESTER_TEST(q_unanswered, gpuread_latch,
    uint32_t q = query(4);
    uint32_t z = query(0);
    uint32_t q7 = query(7);
    ramsyscall_printf("OBS q_unanswered idx4 %08x idx0 %08x idx7 %08x\n", q, z, q7);
    cester_assert_int_eq(1, s_ok);
    cester_assert_uint_eq(DRAWEND, z);
)

// A read of two words or more leaves its first word in GPUREAD, for every
// shape here. A one-word read (2x1) leaves an older word instead; printed only.
CESTER_TEST(end_sizes, gpuread_latch,
    static const uint8_t shapes[][2] = {{3, 1}, {4, 1}, {6, 1}, {8, 1}, {16, 1}, {32, 1}, {64, 1},
                                        {4, 2}, {8, 2}, {16, 2}, {2, 4}, {6, 3}};
    endArm(2, 1);
    for (unsigned i = 0; i < sizeof(shapes) / sizeof(shapes[0]); i++) {
        endArm(shapes[i][0], shapes[i][1]);
        cester_assert_int_eq(0, s_bad);
        cester_assert_int_eq(0, s_m0);
        cester_assert_int_eq(0, s_m1);
    }
    cester_assert_int_eq(1, s_ok);
)
