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

// Two delays on the way out of the GTE:
//   - mfc2 and cfc2 have the CPU's load delay: the next opcode still sees the
//     old value of the GPR, the one after it the new value.
//   - a write to IRGB (cop2r28) reaches IR3 one cycle before IR1 and IR2.
// Each arm is its own function, called through KSEG0 a second time, so from
// the i-cache, and through KSEG1.

#ifndef GTE_READ_DELAY_HELPERS_DEFINED
#define GTE_READ_DELAY_HELPERS_DEFINED

typedef uint32_t (*ReadDelayFn)(uint32_t before, uint32_t after);

#define NOPS(n) ".rept " #n "\nnop\n.endr\n"

#define LOAD_FN(name, write, read, n)                                       \
    static uint32_t __attribute__((noinline)) name##n(uint32_t before, uint32_t after) { \
        uint32_t r;                                                         \
        __asm__ volatile(".set push\n.set noreorder\n"                      \
                         "move $t0, %1\n" write " %2, $5\n" NOPS(8)         \
                         read " $t0, $5\n" NOPS(n)                          \
                         "move %0, $t0\nnop\n.set pop"                      \
                         : "=&r"(r) : "r"(before), "r"(after) : "t0");      \
        return r;                                                           \
    }

// cop2r5 is VZ2, a sign extended halfword; control register 5 is TRX, a word
LOAD_FN(mfc2Delay, "mtc2", "mfc2", 0)
LOAD_FN(mfc2Delay, "mtc2", "mfc2", 1)
LOAD_FN(cfc2Delay, "ctc2", "cfc2", 0)
LOAD_FN(cfc2Delay, "ctc2", "cfc2", 1)

#define IRGB_FN(ir, reg, n)                                                      \
    static uint32_t __attribute__((noinline)) irgb##ir##n(uint32_t before, uint32_t after) { \
        uint32_t r;                                                         \
        __asm__ volatile(".set push\n.set noreorder\n"                      \
                         "mtc2 %1, $28\n" NOPS(8)                           \
                         "mtc2 %2, $28\n" NOPS(n)                           \
                         "mfc2 %0, $" #reg "\nnop\n.set pop"           \
                         : "=&r"(r) : "r"(before), "r"(after));             \
        return r;                                                           \
    }
#define IRGB_FNS(n) IRGB_FN(1, 9, n) IRGB_FN(2, 10, n) IRGB_FN(3, 11, n)
IRGB_FNS(0) IRGB_FNS(1) IRGB_FNS(2) IRGB_FNS(3) IRGB_FNS(4)

static uint32_t callArm(ReadDelayFn fn, int cached, uint32_t before, uint32_t after) {
    uint32_t sr, r;
    if (!cached) fn = (ReadDelayFn)((uint32_t)fn | 0xa0000000u);
    __asm__ volatile("mfc0 %0, $12\nnop" : "=r"(sr));
    __asm__ volatile("mtc0 %0, $12\nnop\nnop" : : "r"((sr & ~1u) | 0x40000000u));
    fn(before, after);
    r = fn(before, after);
    __asm__ volatile("mtc0 %0, $12\nnop\nnop" : : "r"(sr));
    return r;
}

static unsigned irgbMismatches(int cached) {
    static const ReadDelayFn fns[3][5] = {
        {irgb10, irgb11, irgb12, irgb13, irgb14},
        {irgb20, irgb21, irgb22, irgb23, irgb24},
        {irgb30, irgb31, irgb32, irgb33, irgb34},
    };
    unsigned bad = 0;
    for (unsigned ir = 0; ir < 3; ir++) {
        unsigned need = !cached ? 1 : ir == 2 ? 2 : 3;
        for (unsigned n = 0; n < 5; n++) {
            // 1 and 1Fh in all three components: 0080h, then 0F80h
            uint32_t got = callArm(fns[ir][n], cached, 0x0421, 0x7fff);
            uint32_t want = n >= need ? 0x0f80 : 0x0080;
            if (got == want) continue;
            bad++;
            ramsyscall_printf("  IR%d %s nops=%d: expected %04x, got %04x\n", ir + 1, cached ? "cached" : "uncached", n, want, got);
        }
    }
    return bad;
}

#endif

CESTER_TEST(mfc2_load_delay, gte_read_delay,
    for (int cached = 0; cached < 2; cached++) {
        uint32_t none = callArm(mfc2Delay0, cached, 0x5555, 0x1234);
        uint32_t one = callArm(mfc2Delay1, cached, 0x5555, 0x1234);
        cester_assert_uint_eq(0x5555, none);
        cester_assert_uint_eq(0x1234, one);
    }
)

CESTER_TEST(cfc2_load_delay, gte_read_delay,
    for (int cached = 0; cached < 2; cached++) {
        uint32_t none = callArm(cfc2Delay0, cached, 0x5555, 0x12345678);
        uint32_t one = callArm(cfc2Delay1, cached, 0x5555, 0x12345678);
        cester_assert_uint_eq(0x5555, none);
        cester_assert_uint_eq(0x12345678, one);
    }
)

// From the i-cache IR3 needs two opcodes after the IRGB write, IR1 and IR2
// three. Before that they still hold the previous color.
CESTER_MAYBE_TEST(irgb_to_ir_cached, gte_read_delay,
    unsigned bad = irgbMismatches(1);
    cester_assert_uint_eq(0, bad);
)

// One uncached opcode is long enough for all three.
CESTER_MAYBE_TEST(irgb_to_ir_uncached, gte_read_delay,
    unsigned bad = irgbMismatches(0);
    cester_assert_uint_eq(0, bad);
)
