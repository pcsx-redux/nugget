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

// A(9Fh) SetMem(megabytes): what it writes to 1F801060h and to the RAM size
// word at 00000060h. The register is put back as soon as the call returns.
//
// ROM versions up to 2.0 store the constant 0880h or 0B80h. Version 2.1 and
// later change bits 8-10 only.

#include <stdint.h>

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

CESTER_BODY(
    #define DRAM_CTRL (*(volatile uint32_t *)0xbf801060)
    #define RAM_MEGABYTES (*(volatile uint32_t *)0xa0000060)

    struct Result {
        uint32_t start;
        uint32_t reg;
        uint32_t megabytes;
    };

    static int s_interruptsWereEnabled;
    static uint32_t s_reg;
    static uint32_t s_megabytes;
    static uint32_t s_kept;
    static int s_constant;

    static struct Result callSetMem(int megabytes, uint32_t start) {
        struct Result r;
        ramsyscall_printf("SETMEM calling SetMem(%d)\n", megabytes);
        RAM_MEGABYTES = 0x5a5a;
        DRAM_CTRL = start;
        r.start = DRAM_CTRL & 0xffff;
        register int a0 __asm__("a0") = megabytes;
        register int t1 __asm__("t1") = 0x9f;
        register int t2 __asm__("t2") = 0xa0;
        __asm__ volatile(".set push\n.set noreorder\naddiu $sp, -24\njalr $t2\nnop\naddiu $sp, 24\n.set pop"
                         : "+r"(a0), "+r"(t1), "+r"(t2)
                         :
                         : "at", "v0", "v1", "a1", "a2", "a3", "t0", "t3", "t4", "t5", "t6", "t7", "t8", "t9", "ra",
                           "memory");
        r.reg = DRAM_CTRL;
        r.megabytes = RAM_MEGABYTES;
        DRAM_CTRL = s_reg;
        RAM_MEGABYTES = s_megabytes;
        r.reg &= 0xffff;
        ramsyscall_printf("SETMEM   register %04x -> %04x, word %x\n", r.start, r.reg, r.megabytes);
        return r;
    }
)

CESTER_BEFORE_ALL(setmem,
    s_interruptsWereEnabled = enterCriticalSection();
    s_reg = DRAM_CTRL & 0xffff;
    s_megabytes = RAM_MEGABYTES;
    // The kernel date in BCD is the same from version 1.0 to 2.1. Version 2.1
    // is told apart by the text "System ROM Version 2.1" at BFC7FF32h.
    const volatile char *version = (const volatile char *)0xbfc7ff45;
    s_constant = (*(volatile uint32_t *)0xbfc00100 == 0x19940922) &&
                 !((version[0] == '2') && (version[2] == '1'));
    s_kept = s_constant ? 0x0880 : (s_reg & ~0x700);
    ramsyscall_printf("SETMEM at entry: register %04x, word %x\n", s_reg, s_megabytes);
)

CESTER_AFTER_ALL(setmem,
    DRAM_CTRL = s_reg;
    RAM_MEGABYTES = s_megabytes;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

// The BIOS leaves the register set for 8 MB and the word at 2. Bit 3 is set by
// kernels from 4 December 1995 on, not by the earlier ones.
CESTER_TEST(boot_values_disagree, setmem,
    uint32_t date = *(volatile uint32_t *)0xbfc00100;
    ramsyscall_printf("SETMEM kernel date %08x\n", date);
    cester_assert_uint_eq(date >= 0x19951204 ? 0x0b88 : 0x0b80, s_reg);
    cester_assert_uint_eq(2, s_megabytes);
)

CESTER_TEST(two_megabytes, setmem,
    struct Result r = callSetMem(2, s_reg);
    cester_assert_uint_eq(s_kept, r.reg);
    cester_assert_uint_eq(2, r.megabytes);
)

CESTER_TEST(eight_megabytes, setmem,
    // Start from the 2 MB setting, so that the change is seen.
    struct Result r = callSetMem(8, s_reg & ~0x700);
    cester_assert_uint_eq(s_reg & ~0x700, r.start);
    cester_assert_uint_eq(s_kept | 0x300, r.reg);
    cester_assert_uint_eq(8, r.megabytes);
)

// The rest of the register. Bit 4 lengthens the refresh interval a little and
// does no harm. ROM versions up to 2.0 lose it.
CESTER_TEST(other_bits, setmem,
    struct Result two = callSetMem(2, s_reg | 0x10);
    struct Result eight = callSetMem(8, s_reg | 0x10);
    uint32_t bit = s_constant ? 0 : 0x10;
    cester_assert_uint_eq(s_reg | 0x10, two.start);
    cester_assert_uint_eq(s_kept | bit, two.reg);
    cester_assert_uint_eq(s_kept | 0x300 | bit, eight.reg);
)

// Retail kernels know 2 and 8 only. Other sizes change neither.
CESTER_MAYBE_TEST(other_sizes_ignored, setmem,
    struct Result four = callSetMem(4, s_reg);
    struct Result sixteen = callSetMem(16, s_reg);
    cester_assert_uint_eq(s_reg, four.reg);
    cester_assert_uint_eq(0x5a5a, four.megabytes);
    cester_assert_uint_eq(s_reg, sixteen.reg);
    cester_assert_uint_eq(0x5a5a, sixteen.megabytes);
)
