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

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

/* What lbu, lhu, lwl and lwr read from the registers inside the CPU, the MDEC
 * and the SPU: the matching part of the word. Any load of a timer's mode clears
 * the flag for its target, even one that reads other bytes. SIO1 is left out, as it may
 * carry the output of the test.
 */

CESTER_BODY(
#define R32(a) (*(volatile uint32_t *)(a))
#define R16(a) (*(volatile uint16_t *)(a))
#define R8(a) (*(volatile uint8_t *)(a))

    static uint32_t lwl(uint32_t a, uint32_t v) {
        __asm__ volatile(".set push\n.set noreorder\nnop\nlwl %0, 0(%1)\nnop\nnop\n.set pop\n" : "+r"(v) : "r"(a));
        return v;
    }
    static uint32_t lwr(uint32_t a, uint32_t v) {
        __asm__ volatile(".set push\n.set noreorder\nnop\nlwr %0, 0(%1)\nnop\nnop\n.set pop\n" : "+r"(v) : "r"(a));
        return v;
    }

    // Reads the register at every width and offset. bits says which ones hold
    // value, the others are only printed.
    static int check(const char *name, uint32_t a, uint32_t value, uint32_t bits) {
        int bad = 0;
        uint32_t w = R32(a);
        uint32_t h0 = R16(a), h2 = R16(a + 2);
        uint32_t b[4], l[4], r[4];
        for (int i = 0; i < 4; i++) b[i] = R8(a + i);
        for (int i = 0; i < 4; i++) l[i] = lwl(a + i, 0x11223344);
        for (int i = 0; i < 4; i++) r[i] = lwr(a + i, 0x11223344);
        uint32_t after = R32(a);
        bad += ((w ^ value) & bits) != 0;
        bad += ((h0 ^ value) & bits & 0xffff) != 0;
        bad += ((h2 ^ (value >> 16)) & (bits >> 16)) != 0;
        for (int i = 0; i < 4; i++) bad += ((b[i] ^ (value >> (8 * i))) & (bits >> (8 * i)) & 0xff) != 0;
        for (int i = 0; i < 4; i++) {
            uint32_t left = 24 - 8 * i;
            uint32_t right = 8 * i;
            uint32_t keepL = left ? 0x11223344 & ((1u << left) - 1) : 0;
            uint32_t keepR = right ? 0x11223344 & ~(0xffffffffu >> right) : 0;
            uint32_t goodL = bits << left | (left ? (1u << left) - 1 : 0);
            uint32_t goodR = bits >> right | ~(0xffffffffu >> right);
            bad += ((l[i] ^ (value << left | keepL)) & goodL) != 0;
            bad += ((r[i] ^ (value >> right | keepR)) & goodR) != 0;
        }
        bad += ((after ^ value) & bits) != 0;
        ramsyscall_printf("LOAD %s %08x want %08x/%08x: lw %08x lhu %04x %04x lbu %02x %02x %02x %02x lwl %08x %08x %08x %08x lwr %08x %08x %08x %08x lw %08x bad=%d\n",
            name, a, value, bits, w, h0, h2, b[0], b[1], b[2], b[3], l[0], l[1], l[2], l[3], r[0], r[1], r[2], r[3], after, bad);
        return bad;
    }
    static int s_crit;
)

CESTER_BEFORE_ALL(narrow_loads, s_crit = enterCriticalSection();)
CESTER_AFTER_ALL(narrow_loads, if (s_crit) leaveCriticalSection();)

CESTER_TEST(memory_control, narrow_loads,
    int bad = 0;
    for (uint32_t a = 0xbf801000; a <= 0xbf801020; a += 4) bad += check("MEMCTRL", a, R32(a), 0xffffffff);
    bad += check("RAM_SIZE", 0xbf801060, R32(0xbf801060), 0xffff);
    cester_assert_int_eq(0, bad);
)

CESTER_TEST(interrupts, narrow_loads,
    uint32_t mask = R32(0xbf801074);
    // The CD-ROM's bit is a quiet one with no command running, so it stays as it is.
    R32(0xbf801074) = 0x2a5;
    int bad = check("I_MASK", 0xbf801074, 0x2a5, 0x7ff);
    R32(0xbf801074) = mask;
    // Something to read: a vblank waits.
    uint32_t n = 0;
    while (!(R32(0xbf801070) & 1) && n < 2000000) n++;
    bad += check("I_STAT", 0xbf801070, R32(0xbf801070) & 0x7ff, 0x7ff);
    cester_assert_uint_lt(n, 2000000);
    cester_assert_int_eq(0, bad);
)

CESTER_TEST(dma, narrow_loads,
    int bad = 0;
    for (int i = 0; i < 7; i++) {
        uint32_t base = 0xbf801080 + 16 * i;
        uint32_t madr = R32(base), bcr = R32(base + 4), chcr = R32(base + 8);
        R32(base) = 0x00123456 + 0x111110 * i;
        bad += check("MADR", base, 0x00123456 + 0x111110 * i, 0xffffffff);
        R32(base + 4) = 0x89abcdef;
        bad += check("BCR", base + 4, 0x89abcdef, 0xffffffff);
        // Not started, so only the settings are there. DMA6 has none.
        R32(base + 8) = 0x00430602;
        bad += check("CHCR", base + 8, i == 6 ? 2 : 0x00430602, 0xffffffff);
        R32(base + 8) = chcr & ~0x11000000;
        R32(base + 4) = bcr;
        R32(base) = madr;
    }
    uint32_t dpcr = R32(0xbf8010f0), dicr = R32(0xbf8010f4);
    R32(0xbf8010f0) = 0x01234567;
    bad += check("DPCR", 0xbf8010f0, 0x01234567, 0xffffffff);
    R32(0xbf8010f0) = dpcr;
    R32(0xbf8010f4) = 0x7f550015;
    bad += check("DICR", 0xbf8010f4, 0x00550015, 0xffffffff);
    R32(0xbf8010f4) = dicr & 0x00ff7fff;
    cester_assert_int_eq(0, bad);
)

// Timer 2 in synchronization mode 0 stands still.
CESTER_MAYBE_TEST(timers, narrow_loads,
    uint32_t mode = R32(0xbf801124) & 0x3ff, target = R32(0xbf801128) & 0xffff;
    R32(0xbf801124) = 0x0001;
    R32(0xbf801120) = 0x1234;
    R32(0xbf801128) = 0xabcd;
    int bad = check("T2_COUNT", 0xbf801120, 0x1234, 0xffff);
    bad += check("T2_TARGET", 0xbf801128, 0xabcd, 0xffff);
    (void)R32(0xbf801124);  // Clears bits 11 and 12.
    bad += check("T2_MODE", 0xbf801124, 0x0401, 0xffff);
    R32(0xbf801124) = 0x02d1;
    (void)R32(0xbf801124);
    bad += check("T2_MODE", 0xbf801124, 0x06d1, 0xf7ff);
    R32(0xbf801128) = target;
    R32(0xbf801124) = mode;
    cester_assert_int_eq(0, bad);
)

// Every load of the mode clears the bit that says the target was reached.
CESTER_MAYBE_TEST(timer_flag, narrow_loads,
    uint32_t mode = R32(0xbf801124) & 0x3ff, target = R32(0xbf801128) & 0xffff;
    uint32_t left[8];
    uint32_t seen[8];
    for (int i = 0; i < 8; i++) {
        R32(0xbf801128) = 0x20;
        R32(0xbf801124) = 0x0000;
        for (volatile int j = 0; j < 100; j++);
        switch (i) {
            case 0: seen[i] = R32(0xbf801124); break;
            case 1: seen[i] = R16(0xbf801124); break;
            case 2: seen[i] = R16(0xbf801126); break;
            case 3: seen[i] = R8(0xbf801124); break;
            case 4: seen[i] = R8(0xbf801125); break;
            case 5: seen[i] = R8(0xbf801126); break;
            case 6: seen[i] = R8(0xbf801127); break;
            case 7: seen[i] = 0; break;
        }
        // The counter is past the target and doesn't come back for 65536 cycles.
        left[i] = (R32(0xbf801124) >> 11) & 1;
        ramsyscall_printf("FLAG load %d: %08x, then bit 11 = %d\n", i, seen[i], left[i]);
    }
    R32(0xbf801128) = target;
    R32(0xbf801124) = mode;
    for (int i = 0; i < 7; i++) cester_assert_uint_eq(0, left[i]);
    cester_assert_uint_eq(1, left[7]);
)

CESTER_TEST(sio, narrow_loads,
    int bad = 0;
    uint32_t mode = R16(0xbf801048), ctrl = R16(0xbf80104a), baud = R16(0xbf80104e);
    R16(0xbf80104a) = 0;
    R16(0xbf801048) = 0x000d;
    R16(0xbf80104e) = 0x1234;
    bad += check("JOY_STAT", 0xbf801044, 0x5, 0x7ff);
    bad += check("JOY_MODE_CTRL", 0xbf801048, 0x0000000d, 0xffffffff);
    bad += check("JOY_BAUD", 0xbf80104c, 0x12340000, 0xffff0000);
    R16(0xbf801048) = mode;
    R16(0xbf80104e) = baud;
    R16(0xbf80104a) = ctrl;
    cester_assert_int_eq(0, bad);
)

CESTER_TEST(mdec, narrow_loads,
    R32(0xbf801824) = 0x80000000;
    for (volatile int i = 0; i < 1000; i++);
    int bad = check("MDEC1", 0xbf801824, 0x80040000, 0xffffffff);
    cester_assert_int_eq(0, bad);
)

CESTER_TEST(spu, narrow_loads,
    uint16_t left = R16(0xbf801db0), right = R16(0xbf801db2);
    R16(0xbf801db0) = 0x1357;
    R16(0xbf801db2) = 0x2468;
    int bad = check("CD_VOLUME", 0xbf801db0, 0x24681357, 0xffffffff);
    R16(0xbf801db0) = left;
    R16(0xbf801db2) = right;
    cester_assert_int_eq(0, bad);
)
