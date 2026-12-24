/*

MIT License

Copyright (c) 2020 PCSX-Redux authors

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

#include "common/hardware/dma.h"
#include "common/hardware/hwregs.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

#include "../cop0/cester-cop0.c"

CESTER_TEST(cpu_quiet, cpu_tests,
    for (unsigned i = 0; i < 200000; i++) __asm__ volatile("");
    cester_assert_uint_eq(0, s_got40);
    cester_assert_uint_eq(0, s_got80);
)

CESTER_TEST(cpu_LWR_LWL_half, cpu_tests,
    uint32_t buff[2] = {0x11223344, 0x55667788};
    // when lwl is used alone, while waiting properly for the
    // delayed load, the register will be masked out
    uint32_t out = cpu_LWR_LWL_half(buff, 0xaabbccdd);
    cester_assert_uint_eq(0x88bbccdd, out);
)

CESTER_TEST(cpu_LWR_LWL_nodelay, cpu_tests,
    uint32_t buff[2] = {0x11223344, 0x55667788};
    // lwl and lwr are interlocked, so if you run both
    // right after another, on the same register, they
    // will cumulate delays, so not waiting the one-cycle
    // delay will still return the original, untouched value
    uint32_t out = cpu_LWR_LWL_nodelay(buff, 0xaabbccdd);
    cester_assert_uint_eq(0xaabbccdd, out);
)

CESTER_TEST(cpu_LWR_LWL_delayed, cpu_tests,
    uint32_t buff[2] = {0x11223344, 0x55667788};
    // this is the proper way of using lwl/lwr, waiting
    // one instruction to read the value of the register;
    // this test is here to ensure that there's no breakage
    // from the previous quirks fixes
    uint32_t out = cpu_LWR_LWL_delayed(buff, 0xaabbccdd);
    cester_assert_uint_eq(0x88112233, out);
)

CESTER_TEST(cpu_LWR_LWL_load_different, cpu_tests,
    uint32_t buff[3] = {0x11223344, 0x55667788, 0xaabbccdd};
    uint32_t out = cpu_LWR_LWL_load_different(buff, 0xeeffeffe);
    cester_assert_uint_eq(0x88556677, out);
)

CESTER_TEST(cpu_LW_LWR, cpu_tests,
    uint32_t buff[3] = {0x11223344, 0x55667788, 0xaabbccdd};
    uint32_t out = cpu_LW_LWR(buff, 0xeeffeffe);
    cester_assert_uint_eq(0xaa112233, out);
)

CESTER_TEST(cpu_delayed_load, cpu_tests,
    uint32_t buff[1] = {1};
    // As lw has a delayed load, the old value of the loaded
    // register is still available for one instruction, so
    // this test ensures that the delayed load is properly
    // handled.
    uint32_t out = cpu_delayed_load(buff, 0);
    cester_assert_uint_eq(0, out);
)

CESTER_TEST(cpu_delayed_load_cancelled, cpu_tests,
    uint32_t buff[1] = {1};
    // Despite lw having a delayed load, it also interlocks
    // with other instructions, so if you run a lw and a
    // move into the same register, the delayed load is
    // cancelled, and the register will contain the new
    // value
    uint32_t out = cpu_delayed_load_cancelled(buff, 0);
    cester_assert_uint_eq(0, out);
)

CESTER_TEST(cpu_delayed_load_load, cpu_tests,
    uint32_t buff[2] = {1, 2};
    // The above becomes complicated once you have two
    // lw instructions in a row loading the same register
    uint64_t out = cpu_delayed_load_load(buff, 4);
    out = ((out >> 16) | out) & 0xffffffff;
    cester_assert_uint_eq(0x00020004, out);
)

CESTER_TEST(cpu_BRANCH_BRANCH_slot, cpu_tests,
    // running a branch in a branch delay slot is technically
    // not allowed, but some games still do this, and the
    // behavior is deterministic; read the assembly code
    // for the appropriate comments explaining how this works
    uint32_t out = branchbranch1();
    cester_assert_uint_eq(0x189, out);
    out = branchbranch2();
    cester_assert_uint_eq(9, out);
)

// the first of the two branches is not taken here, so the slot of
// the second one is an ordinary instruction, and runs once; $v1 is
// 1, from memory, so that a recompiler can't tell in advance; the
// result counts the slot, plus 16 if the second one isn't taken
#define UNTAKEN(first, second)                                                    \
    ({                                                                            \
        static volatile uint32_t s_one = 1;                                       \
        register uint32_t one asm("v1") = s_one;                                  \
        register uint32_t out asm("v0");                                          \
        __asm__ __volatile__(".set push\n.set noreorder\n"                        \
                             "li $v0, 0\nnop\n"                                    \
                             first ", 2f\n" second "\naddiu $v0, 1\n"            \
                             "addiu $v0, 16\n1:nop\n2:nop\n.set pop\n"           \
                             : "=&r"(out) : "r"(one));                            \
        out;                                                                      \
    })
CESTER_MAYBE_TEST(cpu_untaken_BRANCH_BRANCH_slot, cpu_tests,
    uint32_t out = UNTAKEN("bne $0, $0", "bne $0, $0, 1f");
    cester_assert_uint_eq(17, out);
    out = UNTAKEN("beq $v1, $0", "blez $v1, 1f");
    cester_assert_uint_eq(17, out);
    out = UNTAKEN("beq $v1, $0", "bne $v1, $v1, 1f");
    cester_assert_uint_eq(17, out);
    out = UNTAKEN("beq $v1, $0", "bgtz $v1, 1f");
    cester_assert_uint_eq(1, out);
    // the target of the second one is the instruction after its
    // slot, so it goes there either way
    out = UNTAKEN("beq $v1, $0", "blez $v1, . + 8");
    cester_assert_uint_eq(17, out);
    out = UNTAKEN("beq $v1, $0", "bgtz $v1, . + 8");
    cester_assert_uint_eq(17, out);
)

// a branch or jump that links, in the slot of a taken branch,
// links to the instruction after its own slot; that slot is at
// the target of the first branch, where $t0 points
#define LINK_IN_SLOT(second)                                                      \
    ({                                                                            \
        static volatile uint32_t s_one = 1;                                       \
        register uint32_t one asm("v1") = s_one;                                  \
        register uint32_t link asm("v0");                                         \
        __asm__ __volatile__(".set push\n.set noreorder\n.set noat\n"            \
                             "la $t0, 1f\nla $t1, 2f\nnop\n"                      \
                             "bgtz $v1, 1f\n" second "\n"                        \
                             "nop\nnop\n1:nop\n2:nop\n"                          \
                             "subu $v0, $ra, $t0\n.set pop\n"                    \
                             : "=&r"(link) : "r"(one) : "t0", "t1", "ra");        \
        link;                                                                     \
    })
CESTER_MAYBE_TEST(cpu_link_in_a_taken_slot, cpu_tests,
    uint32_t link = LINK_IN_SLOT("jal 2f");
    cester_assert_uint_eq(4, link);
    link = LINK_IN_SLOT("jalr $t1");
    cester_assert_uint_eq(4, link);
    // the offset of these two counts from the target of the first
    // branch as well, so the taken one goes to 2
    link = LINK_IN_SLOT("bgezal $v1, . + 8");
    cester_assert_uint_eq(4, link);
    link = LINK_IN_SLOT("bltzal $v1, . + 8");
    cester_assert_uint_eq(4, link);
)

CESTER_TEST(cpu_JUMP_JUMP_slot, cpu_tests,
    // while branches are relative PC adjustments, jumps
    // are absolute; this is technically the same test as
    // above, but without the relative quirkness
    uint32_t out = jumpjump1();
    cester_assert_uint_eq(0x69, out);
    out = jumpjump2();
    cester_assert_uint_eq(21, out);
)

// the CPU allows for division by zero, and when
// doing so, the hi register will contain the dividend,
// while the lo register will contain -1; some games
// rely on this behavior to work properly
CESTER_TEST(cpu_DIV_by_zero, cpu_tests,
    int32_t hi, lo;
    __asm__ __volatile__(
        "li    $v0, 0x55555555\n"
        "mthi  $v0\n"
        "mtlo  $v0\n"
        "nop\n"
        "div   $0, $0\n"
        "mfhi  %0\n"
        "mflo  %1\n"
        "nop\n"
        : "=r"(hi), "=r"(lo) : : "v0"
    );

    cester_assert_int_eq(0, hi);
    cester_assert_int_eq(-1, lo);

    __asm__ __volatile__(
        "li    $v0, 0x55555555\n"
        "mthi  $v0\n"
        "mtlo  $v0\n"
        "li    $v0, 42\n"
        ".word 0x0040001a\n" // any attempt at doing a div here will result
                             // in the compiler being too smart for its own good
        "mfhi  %0\n"
        "mflo  %1\n"
        "nop\n"
        : "=r"(hi), "=r"(lo) : : "v0"
    );

    cester_assert_int_eq(42, hi);
    cester_assert_int_eq(-1, lo);
)

CESTER_TEST(cpu_DIVU_by_zero, cpu_tests,
    int32_t hi, lo;
    __asm__ __volatile__(
        "li    $v0, 0x55555555\n"
        "mthi  $v0\n"
        "mtlo  $v0\n"
        "nop\n"
        "divu  $0, $0\n"
        "mfhi  %0\n"
        "mflo  %1\n"
        "nop\n"
        : "=r"(hi), "=r"(lo) : : "v0"
    );

    cester_assert_int_eq(0, hi);
    cester_assert_int_eq(-1, lo);

    __asm__ __volatile__(
        "li    $v0, 0x55555555\n"
        "mthi  $v0\n"
        "mtlo  $v0\n"
        "li    $v0, 42\n"
        ".word 0x0040001b\n" // any attempt at doing a divu here will result
                             // in the compiler being too smart for its own good
        "mfhi  %0\n"
        "mflo  %1\n"
        "nop\n"
        : "=r"(hi), "=r"(lo) : : "v0"
    );

    cester_assert_int_eq(42, hi);
    cester_assert_int_eq(-1, lo);
)

// Division never raises an exception. By zero, hi is the dividend and lo is -1,
// or +1 for a negative signed dividend; 80000000h / -1 gives 80000000h, no
// remainder.
CESTER_TEST(cpu_DIV_edge_results, cpu_tests,
    static const uint32_t rows[11][5] = {
        // signed, rs, rt, hi, lo
        {1, 0x00000001, 0, 0x00000001, 0xffffffff},
        {1, 0x7fffffff, 0, 0x7fffffff, 0xffffffff},
        {1, 0x80000000, 0, 0x80000000, 0x00000001},
        {1, 0x80000001, 0, 0x80000001, 0x00000001},
        {1, 0xffffffff, 0, 0xffffffff, 0x00000001},
        {1, 0x80000000, 0xffffffff, 0x00000000, 0x80000000},
        {1, 0xffffff9c, 7, 0xfffffffe, 0xfffffff2},
        {0, 0x7fffffff, 0, 0x7fffffff, 0xffffffff},
        {0, 0x80000000, 0, 0x80000000, 0xffffffff},
        {0, 0xffffffff, 0, 0xffffffff, 0xffffffff},
        {0, 0x80000000, 0xffffffff, 0x80000000, 0x00000000}};
    for (unsigned i = 0; i < 11; i++) {
        uint32_t hi, lo;
        // hi and lo start out as values no row expects
        __asm__ __volatile__("mthi  %0\nmtlo  %0\nnop\nnop\n" : : "r"(0x55555555));
        // the $0 form keeps the assembler from adding its own checks
        if (rows[i][0]) {
            __asm__ __volatile__("div   $0, %2, %3\nmfhi  %0\nmflo  %1\nnop\nnop\n"
                                 : "=&r"(hi), "=r"(lo) : "r"(rows[i][1]), "r"(rows[i][2]));
        } else {
            __asm__ __volatile__("divu  $0, %2, %3\nmfhi  %0\nmflo  %1\nnop\nnop\n"
                                 : "=&r"(hi), "=r"(lo) : "r"(rows[i][1]), "r"(rows[i][2]));
        }
        cester_assert_uint_eq(rows[i][3], hi);
        cester_assert_uint_eq(rows[i][4], lo);
    }
    cester_assert_uint_eq(0, s_got80);
)

// Both operands are known constants in the same block, which is the case a
// recompiler can fold at compile time.
CESTER_TEST(cpu_MULT_constant_operands, cpu_tests,
    uint32_t hi, lo;
    __asm__ __volatile__(
        "li    $v0, 0x55555555\n"
        "mthi  $v0\n"
        "mtlo  $v0\n"
        "li    $v0, 256\n"
        "li    $v1, 384\n"
        "mult  $v0, $v1\n"
        "mflo  %1\n"
        "mfhi  %0\n"
        "nop\n"
        : "=r"(hi), "=r"(lo) : : "v0", "v1"
    );

    cester_assert_uint_eq(0, hi);
    cester_assert_uint_eq(98304, lo);

    __asm__ __volatile__(
        "li    $v0, 0x55555555\n"
        "mthi  $v0\n"
        "mtlo  $v0\n"
        "li    $v0, -3\n"
        "li    $v1, 0x40000001\n"
        "mult  $v0, $v1\n"
        "mflo  %1\n"
        "mfhi  %0\n"
        "nop\n"
        : "=r"(hi), "=r"(lo) : : "v0", "v1"
    );

    cester_assert_uint_eq(0xffffffff, hi);
    cester_assert_uint_eq(0x3ffffffd, lo);

    __asm__ __volatile__(
        "li    $v0, 0x55555555\n"
        "mthi  $v0\n"
        "mtlo  $v0\n"
        "li    $v0, 0x10000\n"
        "li    $v1, 0x8000\n"
        "mult  $v0, $v1\n"
        "mflo  %1\n"
        "mfhi  %0\n"
        "nop\n"
        : "=r"(hi), "=r"(lo) : : "v0", "v1"
    );

    cester_assert_uint_eq(0, hi);
    cester_assert_uint_eq(0x80000000, lo);

    __asm__ __volatile__(
        "li    $v0, 0x55555555\n"
        "mthi  $v0\n"
        "mtlo  $v0\n"
        "li    $v0, -7\n"
        "li    $v1, 5\n"
        "mult  $v0, $v1\n"
        "mflo  %1\n"
        "mfhi  %0\n"
        "nop\n"
        : "=r"(hi), "=r"(lo) : : "v0", "v1"
    );

    cester_assert_uint_eq(0xffffffff, hi);
    cester_assert_uint_eq(0xffffffdd, lo);
)

CESTER_TEST(cpu_MULTU_constant_operands, cpu_tests,
    uint32_t hi, lo;
    __asm__ __volatile__(
        "li    $v0, 0x55555555\n"
        "mthi  $v0\n"
        "mtlo  $v0\n"
        "li    $v0, -3\n"
        "li    $v1, 0x40000001\n"
        "multu $v0, $v1\n"
        "mflo  %1\n"
        "mfhi  %0\n"
        "nop\n"
        : "=r"(hi), "=r"(lo) : : "v0", "v1"
    );

    cester_assert_uint_eq(0x40000000, hi);
    cester_assert_uint_eq(0x3ffffffd, lo);
)

CESTER_TEST(links, cpu_tests,
    uint32_t r = linkandload();
    cester_assert_uint_eq(0, r);
    // the address after the delay slot of the jal
    extern const uint32_t lwandlink_link[];
    r = lwandlink();
    cester_assert_uint_eq((uint32_t)lwandlink_link, r);
)

CESTER_TEST(delayslot_load_first_entry, cpu_tests,
    // A load in the delay slot of a jal into code that has never run: the
    // target's first instruction still sees the old value. The same code is
    // then entered again plainly and with another load pending.
    uint32_t buff[2] = {0x12345678, 0x9abcdef0};
    uint32_t out[6] = {0, 0, 0, 0, 0, 0};
    delayslot_load_first_entry(buff, out);
    cester_assert_uint_eq(0x1111, out[0]);
    cester_assert_uint_eq(0x12345678, out[1]);
    cester_assert_uint_eq(0x12345678, out[2]);
    cester_assert_uint_eq(0x2222, out[3]);
    cester_assert_uint_eq(0x9abcdef0, out[4]);
    cester_assert_uint_eq(3, out[5]);
)

CESTER_TEST(nolink, cpu_tests,
    // a branch that is not taken still links, to the address after its slot
    extern const uint32_t nolink_link[];
    uint32_t r = nolink();
    cester_assert_uint_eq((uint32_t)nolink_link, r);
)

// bltzal and bgezal link whether or not they branch, and with $ra as the
// tested register they test its value from before the link. links.s returns
// whether the branch was taken, and stores the $ra it left behind.
CESTER_MAYBE_TEST(link_register_tested, cpu_tests,
    typedef uint32_t (*LinkFn)(uint32_t ra, uint32_t * link);
    uint32_t bltzal_ra(uint32_t ra, uint32_t * link);
    uint32_t bgezal_ra(uint32_t ra, uint32_t * link);
    extern const uint32_t bltzal_ra_link[];
    extern const uint32_t bgezal_ra_link[];
    // The link address is negative at a KSEG0 address and positive at a KUSEG
    // one, so testing the new $ra would give the same answer for both values.
    static const uint32_t segs[2] = {0x80000000u, 0};
    for (unsigned s = 0; s < 2; s++) {
        LinkFn ltz = (LinkFn)(((uint32_t)bltzal_ra & 0x1fffffffu) | segs[s]);
        LinkFn gez = (LinkFn)(((uint32_t)bgezal_ra & 0x1fffffffu) | segs[s]);
        uint32_t ltzLink = ((uint32_t)bltzal_ra_link & 0x1fffffffu) | segs[s];
        uint32_t gezLink = ((uint32_t)bgezal_ra_link & 0x1fffffffu) | segs[s];
        for (unsigned negative = 0; negative < 2; negative++) {
            uint32_t before = negative ? 0x80000000u : 1;
            uint32_t link = 0;
            uint32_t taken = ltz(before, &link);
            cester_assert_uint_eq(negative, taken);
            cester_assert_uint_eq(ltzLink, link);
            link = 0;
            taken = gez(before, &link);
            cester_assert_uint_eq(!negative, taken);
            cester_assert_uint_eq(gezLink, link);
        }
    }
)

CESTER_TEST(store_ahead, cpu_tests,
    // A constant store patches an instruction a few words further on, which
    // then runs. The second call reuses whatever the first one compiled.
    uint32_t storeahead();
    uint32_t first = storeahead();
    uint32_t second = storeahead();
    cester_assert_uint_eq(1, first);
    cester_assert_uint_eq(1, second);
)
