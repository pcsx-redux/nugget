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
 * gte/store-delay shows that a use of a GTE register sees a new value only with
 * two or more instructions after the mtc2 or ctc2. Here a taken branch is in
 * between, or the write is in its delay slot. The branch and its delay slot
 * count like any other instruction.
 */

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
#define SLOWNOPS "nop\nnop\nnop\nnop\n"
#define OLD_D "li $t0, 2\nmtc2 $t0, $9\nmtc2 $0, $25\n" SLOWNOPS "li $t0, 3\n"
#define OLD_C "li $t0, 5\nctc2 $t0, $2\n" SLOWNOPS "li $t0, 7\n"
#define WRITE_D "mtc2 $t0, $9\n"
#define WRITE_C "ctc2 $t0, $2\n"
#define READ_D "mfc2 %0, $9\nnop\nnop\n"
#define READ_C "cfc2 %0, $2\nnop\nnop\n"
#define SQUARE "cop2 0xa00028\nnop\nnop\nmfc2 %0, $25\nnop\nnop\n"
#define WRITE_OTHER "mtc2 $t0, $10\n"
#define TAKEN(slot) "b 1f\n" slot "nop\n1:\n"

    // Each runs twice in a row. The second time all of it comes from the i-cache, whatever the caller evicts: a miss
    // right after the use gives the write the time to land.
#define ARM(name, code)                                                                                     \
    static uint32_t name(void) {                                                                            \
        uint32_t r;                                                                                         \
        __asm__ volatile(".set push\n.set noreorder\nli $t1, 2\n2:\n" code                                  \
                         "addiu $t1, -1\nbnez $t1, 2b\nnop\n.set pop\n"                                     \
                         : "=&r"(r) : : "t0", "t1");                                                        \
        ramsyscall_printf("%s: %d\n", #name, r);                                                            \
        return r;                                                                                           \
    }

    ARM(readAtTarget, OLD_D TAKEN(WRITE_D) READ_D)
    ARM(readOneLater, OLD_D TAKEN(WRITE_D) "nop\n" READ_D)
    ARM(readTwoLater, OLD_D TAKEN(WRITE_D) "nop\nnop\n" READ_D)
    ARM(readAfterBranch, OLD_D WRITE_D TAKEN("nop\n") READ_D)
    ARM(readInSlot, OLD_D WRITE_D "b 1f\nmfc2 %0, $9\nnop\n1:\nnop\nnop\n")
    ARM(controlAtTarget, OLD_C TAKEN(WRITE_C) READ_C)
    ARM(controlOneLater, OLD_C TAKEN(WRITE_C) "nop\n" READ_C)
    ARM(controlTwoLater, OLD_C TAKEN(WRITE_C) "nop\nnop\n" READ_C)
    // MAC1 has the square of the value that the command used.
    ARM(squareAtTarget, OLD_D TAKEN(WRITE_D) SQUARE)
    ARM(squareOneLater, OLD_D TAKEN(WRITE_D) "nop\n" SQUARE)
    ARM(squareTwoLater, OLD_D TAKEN(WRITE_D) "nop\nnop\n" SQUARE)
    // A write to a register that has no effect on MAC1 counts like a nop.
    ARM(squareAfterOther, OLD_D TAKEN(WRITE_D) WRITE_OTHER SQUARE)
    ARM(squareAfterNopAndOther, OLD_D TAKEN(WRITE_D) "nop\n" WRITE_OTHER SQUARE)

    static uint32_t s_sr;
)

CESTER_BEFORE_ALL(gte_store_delay_branch,
    __asm__ volatile("mfc0 %0, $12\nnop\n" : "=r"(s_sr));
    __asm__ volatile("mtc0 %0, $12\nnop\nnop\n" : : "r"((s_sr & ~1u) | 0x40000000u));
)

CESTER_AFTER_ALL(gte_store_delay_branch,
    __asm__ volatile("mtc0 %0, $12\nnop\nnop\n" : : "r"(s_sr));
)

CESTER_TEST(two_instructions_are_enough, gte_store_delay_branch,
    cester_assert_uint_eq(3, readTwoLater());
    cester_assert_uint_eq(3, readAfterBranch());
    cester_assert_uint_eq(7, controlTwoLater());
    cester_assert_uint_eq(9, squareTwoLater());
    cester_assert_uint_eq(9, squareAfterNopAndOther());
)

CESTER_TEST(read_in_the_delay_slot, gte_store_delay_branch,
    cester_assert_uint_eq(2, readInSlot());
)

CESTER_MAYBE_TEST(write_in_the_delay_slot, gte_store_delay_branch,
    cester_assert_uint_eq(2, readAtTarget());
    cester_assert_uint_eq(2, readOneLater());
    cester_assert_uint_eq(5, controlAtTarget());
    cester_assert_uint_eq(5, controlOneLater());
    cester_assert_uint_eq(4, squareAtTarget());
    cester_assert_uint_eq(4, squareOneLater());
    cester_assert_uint_eq(4, squareAfterOther());
)
