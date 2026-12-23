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

/* The instruction right after a load still reads the register's old value.
 *
 * Each case loads a register, or moves a coprocessor register to it, and reads
 * it in the next instruction, then again with a nop in between. The first read
 * has to give the old value and the second the new one.
 *
 * Passes on SCPH-1000, 1001, 5501, 7001 and 9002.
 */

#include "common/syscalls/syscalls.h"

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
    static uint32_t s_memory[8] __attribute__((aligned(32)));

#define OLD 0x01020304u
#define NEW 0x50607080u
#define OTHER 0x11223344u

/* $t0 and $t2 hold the old value. load gives it the new one, use reads it, and after
 * leaves a result in $v0. $a0 points at s_memory. */
#define RUN(load, gap, use, after, oldValue)                                                                  \
    ({                                                                                                        \
        register uint32_t *memory asm("a0") = s_memory;                                                       \
        register uint32_t result asm("v0");                                                                   \
        register uint32_t old asm("t0") = (oldValue);                                                         \
        s_memory[2] = s_memory[3] = 0xeeeeeeee;                                                               \
        __asm__ volatile(".set push\n.set noreorder\n.set noat\n"                                             \
                         "li $v0, 0\nli $t1, 3\nmove $t2, $t0\nmthi $0\nmtlo $0\nnop\nnop\n"                   \
                         load "\n" gap "\n" use "\nnop\nnop\n" after "\nnop\n.set pop\n"                      \
                         : "=r"(result), "+r"(old), "+r"(memory) :                                            \
                         : "t1", "t2", "ra", "hi", "lo", "memory");                                           \
        result;                                                                                               \
    })

#define CHECK_AFTER(load, use, after, oldValue, newValue, resultOf)                                           \
    do {                                                                                                      \
        cester_assert_uint_eq((uint32_t)(resultOf(oldValue)), RUN(load, "", use, after, oldValue));           \
        cester_assert_uint_eq((uint32_t)(resultOf(newValue)), RUN(load, "nop", use, after, oldValue));        \
    } while (0)

#define CHECK(use, after, resultOf) CHECK_AFTER("lw $t0, 0($a0)", use, after, OLD, NEW, resultOf)

#define SAME(x) (x)
#define TIMES3(x) ((x) * 3u)
#define THIRD(x) ((x) / 3u)
#define PLUS3(x) ((x) + 3u)
#define SHIFTED(x) ((x) << 3)
#define LOWBYTE(x) (0xeeeeee00 | ((x) & 0xff))
#define LOWHALF(x) (0xeeee0000 | ((x) & 0xffff))
#define TOPBYTE(x) (0xeeeeee00 | ((x) >> 24))
#define BOTTOMBYTE(x) (0x00eeeeee | ((x) << 24))
#define ISOLD(x) ((x) == OLD ? 1 : 2)

/* Loads the address of label 2 over that of label 1, and jumps. */
#define JUMP(gap, jump)                                                                                       \
    ({                                                                                                        \
        register uint32_t *memory asm("a0") = &s_memory[4];                                                   \
        register uint32_t result asm("v0");                                                                   \
        __asm__ volatile(".set push\n.set noreorder\n.set noat\n"                                             \
                         "la $t0, 2f\nsw $t0, 0($a0)\nla $t0, 1f\nnop\n"                                      \
                         "lw $t0, 0($a0)\n" gap "\n" jump "\nnop\n"                                          \
                         "1: b 3f\nli $v0, 1\n2: li $v0, 2\n3:\n.set pop\n"                                  \
                         : "=r"(result) : "r"(memory) : "t0", "ra", "memory");                                \
        result;                                                                                               \
    })

/* Two loads of $t0 in a row: the instruction after them reads the value from before both, and
 * the one after that the second one's. */
#define CANCEL(first, second, last)                                                                           \
    do {                                                                                                      \
        cester_assert_uint_eq(OLD, RUN(first, "", second "\nmove $v0, $t0", "", OLD));                        \
        cester_assert_uint_eq((uint32_t)(last), RUN(first, "", second, "move $v0, $t0", OLD));                \
    } while (0)

    static int s_interruptsWereEnabled;
    static uint32_t s_sr;
)

CESTER_BEFORE_ALL(load_delay_tests,
    s_interruptsWereEnabled = enterCriticalSection();
    s_memory[0] = NEW;
    __asm__ volatile("mfc0 %0, $12\nnop\nor %0, %1\nmtc0 %0, $12\nnop\nnop\nmfc0 %0, $12\nnop"
                     : "=&r"(s_sr) : "r"(1 << 30));  /* COP2 on */
)

CESTER_AFTER_ALL(load_delay_tests,
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(alu, load_delay_tests,
    CHECK("addu $v0, $t0, $t1", "", PLUS3);
    CHECK("addu $v0, $t1, $t0", "", PLUS3);
    CHECK("addiu $v0, $t0, 3", "", PLUS3);
    CHECK("sll $v0, $t0, 3", "", SHIFTED);
    CHECK("sllv $v0, $t0, $t1", "", SHIFTED);
)

CESTER_TEST(multiply_and_divide, load_delay_tests,
    CHECK("mult $t0, $t1", "mflo $v0", TIMES3);
    CHECK("mult $t1, $t0", "mflo $v0", TIMES3);
    CHECK("multu $t0, $t1", "mflo $v0", TIMES3);
    CHECK("div $0, $t0, $t1", "mflo $v0", THIRD);
    CHECK("divu $0, $t0, $t1", "mflo $v0", THIRD);
    CHECK("mthi $t0", "mfhi $v0", SAME);
    CHECK("mtlo $t0", "mflo $v0", SAME);
)

CESTER_TEST(stores, load_delay_tests,
    CHECK("sw $t0, 8($a0)", "lw $v0, 8($a0)", SAME);
    CHECK("sh $t0, 8($a0)", "lw $v0, 8($a0)", LOWHALF);
    CHECK("sb $t0, 8($a0)", "lw $v0, 8($a0)", LOWBYTE);
    CHECK("swl $t0, 8($a0)", "lw $v0, 8($a0)", TOPBYTE);
    CHECK("swr $t0, 11($a0)", "lw $v0, 8($a0)", BOTTOMBYTE);
)

CESTER_TEST(branches, load_delay_tests,
    CHECK("beq $t0, $t2, 1f\nli $v0, 1\nli $v0, 2\n1:", "", ISOLD);
    CHECK("bne $t2, $t0, 1f\nli $v0, 2\nli $v0, 1\n1:", "", ISOLD);
)

CESTER_TEST(jumps, load_delay_tests,
    cester_assert_uint_eq(1, JUMP("", "jr $t0"));
    cester_assert_uint_eq(2, JUMP("nop", "jr $t0"));
    cester_assert_uint_eq(1, JUMP("", "jalr $t0"));
    cester_assert_uint_eq(2, JUMP("nop", "jalr $t0"));
)

CESTER_TEST(moves_to_the_gte, load_delay_tests,
    CHECK("mtc2 $t0, $6", "nop\nmfc2 $v0, $6", SAME);
    CHECK("ctc2 $t0, $5", "nop\ncfc2 $v0, $5", SAME);
)

CESTER_TEST(moves_from_coprocessors, load_delay_tests,
    __asm__ volatile("mtc2 %0, $6\nctc2 %0, $5\nnop\nnop\nnop" : : "r"(NEW));
    CHECK_AFTER("mfc0 $t0, $12", "addu $v0, $t0, $0", "", OLD, s_sr, SAME);
    CHECK_AFTER("mfc2 $t0, $6", "addu $v0, $t0, $0", "", OLD, NEW, SAME);
    CHECK_AFTER("cfc2 $t0, $5", "addu $v0, $t0, $0", "", OLD, NEW, SAME);
)

/* A second load, or a move from a coprocessor, into the register a load is on its way
 * to cancels the first one, whose value never shows. */
CESTER_MAYBE_TEST(cancelled_loads, load_delay_tests,
    __asm__ volatile("mtc2 %0, $6\nctc2 %0, $5\nnop\nnop\nnop" : : "r"(OTHER));
    s_memory[1] = OTHER;
    CANCEL("lw $t0, 0($a0)", "lw $t0, 4($a0)", OTHER);
    CANCEL("lw $t0, 0($a0)", "mfc0 $t0, $12", s_sr);
    CANCEL("lw $t0, 0($a0)", "mfc2 $t0, $6", OTHER);
    CANCEL("lw $t0, 0($a0)", "cfc2 $t0, $5", OTHER);
    CANCEL("mfc0 $t0, $12", "lw $t0, 4($a0)", OTHER);
    CANCEL("mfc2 $t0, $6", "mfc0 $t0, $12", s_sr);
    CANCEL("cfc2 $t0, $5", "lw $t0, 4($a0)", OTHER);
)
