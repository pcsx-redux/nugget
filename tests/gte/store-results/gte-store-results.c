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

// Stores of a GTE command's results right behind the command. MAC1, MAC2 and
// MAC3 get a known old value, the command runs, and after N nops three swc2
// in a row store them. Each run records the three words and the time from
// before the command to after the third store, in cycles of root counter 2.
// The same code with a nop in place of the command gives the time without
// a wait. RTPT and NCDT write the three registers more than once.
//
// On the consoles all three words are always the command's final results. The
// stores wait for what is left of the command's time, one cycle less per nop,
// and not at all if only one cycle is left (seen with MVMVA, OP and SQR). mfc2
// in place of swc2, measured with a changed copy of this program, takes the same
// time. Stores to RAM take a varying time, so only those to the scratchpad are
// compared.

#include <stdint.h>

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "common/hardware/cop2.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

#define NOP 0
#define CMD(op) (0x4a000000 | (op))
#define MVMVA_RT CMD(COP2_MVMVA(1, COP2_MX_RT, COP2_V_V0, COP2_CV_TR, 0))

// 12 nops outlast the load of the counter, which would hide a part of the wait.
// The loop runs twice. The second pass, which leaves the result, comes out of
// the instruction cache, and the three registers are set again before it.
#define BLOCK(name, opcode, nops)                                                       \
static __attribute__((noinline)) uint32_t name(volatile uint32_t *out) {                \
    uint32_t t0, t1, n = 2;                                                             \
    __asm__ volatile(".set push\n.set noreorder\n.balign 16\n"                          \
                     "1:\nmtc2 %[o1], $25\nmtc2 %[o2], $26\nmtc2 %[o3], $27\n"          \
                     ".rept 60\nnop\n.endr\n"                                           \
                     "lw %[t0], 0(%[t])\n.rept 12\nnop\n.endr\n"                        \
                     ".word %[op]\n.rept " #nops "\nnop\n.endr\n"                       \
                     "swc2 $25, 0(%[m])\nswc2 $26, 4(%[m])\nswc2 $27, 8(%[m])\n"        \
                     "lw %[t1], 0(%[t])\naddiu %[n], -1\nbnez %[n], 1b\nnop\n"          \
                     ".set pop\n"                                                       \
                     : [t0] "=&r"(t0), [t1] "=&r"(t1), [n] "+&r"(n)                     \
                     : [t] "r"(0xbf801120), [m] "r"(out), [op] "i"(opcode),             \
                       [o1] "r"(OLD1), [o2] "r"(OLD2), [o3] "r"(OLD3)                   \
                     : "memory");                                                       \
    return (t1 - t0) & 0xffff;                                                          \
}
#define BLOCKS(tag, op)                                                                 \
    BLOCK(tag##0, op, 0) BLOCK(tag##1, op, 1) BLOCK(tag##2, op, 2) BLOCK(tag##3, op, 3) BLOCK(tag##4, op, 4) \
    BLOCK(tag##5, op, 5) BLOCK(tag##6, op, 6) BLOCK(tag##7, op, 7) BLOCK(tag##8, op, 8) BLOCK(tag##9, op, 9)
#define REFS(tag) {tag##0, tag##1, tag##2, tag##3, tag##4, tag##5, tag##6, tag##7, tag##8, tag##9}

#define SETCTRL(i) __asm__ volatile("ctc2 %0, $" #i "; nop; nop" : : "r"(ctrl[i]));
#define SETDATA(i, v) __asm__ volatile("mtc2 %0, $" #i "; nop; nop" : : "r"(v));
#define SCRATCH ((volatile uint32_t *)0x1f800000)

CESTER_BODY(

enum { OLD1 = 0x11111111, OLD2 = 0x22222222, OLD3 = 0x33333333, GAPS = 10, RUNS = 64 };
typedef uint32_t (*blockFn)(volatile uint32_t *);
BLOCKS(base, NOP)
BLOCKS(mvmva, MVMVA_RT)
BLOCKS(rtpt, CMD(COP2_RTPT(1, 0)))
BLOCKS(ncdt, CMD(COP2_NCDT(1, 1)))
BLOCKS(op, CMD(COP2_OP_CP(1, 0)))
BLOCKS(sqr, CMD(COP2_SQR(1, 0)))
static const blockFn s_base[GAPS] = REFS(base);
static const blockFn s_mvmva[GAPS] = REFS(mvmva);
static const blockFn s_rtpt[GAPS] = REFS(rtpt);
static const blockFn s_ncdt[GAPS] = REFS(ncdt);
static const blockFn s_op[GAPS] = REFS(op);
static const blockFn s_sqr[GAPS] = REFS(sqr);
static int s_interruptsWereEnabled;

static void setup(void) {
    static const uint32_t ctrl[31] = {
        0x00100800, 0x00200030, 0x00400800, 0x00500060, 0x00000800, 0x00000010, 0x00000020, 0x00000400,
        0x07ff0010, 0x07ff0020, 0x07ff0030, 0x07ff0040, 0x000007ff, 0x00000100, 0x00000200, 0x00000300,
        0x08000800, 0x08000700, 0x08000600, 0x08000500, 0x00000800, 0x00000080, 0x00000040, 0x00000020,
        0x00a00000, 0x00780000, 0x000000c8, 0xfffff000, 0x00140000, 0x00000155, 0x00000100,
    };
    SETCTRL(0) SETCTRL(1) SETCTRL(2) SETCTRL(3) SETCTRL(4) SETCTRL(5) SETCTRL(6) SETCTRL(7) SETCTRL(8) SETCTRL(9) SETCTRL(10) SETCTRL(11) SETCTRL(12) SETCTRL(13) SETCTRL(14) SETCTRL(15)
    SETCTRL(16) SETCTRL(17) SETCTRL(18) SETCTRL(19) SETCTRL(20) SETCTRL(21) SETCTRL(22) SETCTRL(23) SETCTRL(24) SETCTRL(25) SETCTRL(26) SETCTRL(27) SETCTRL(28) SETCTRL(29) SETCTRL(30)
    __asm__ volatile("mtc2 %0, $6; mtc2 %1, $8; nop; nop" : : "r"(0x80406020), "r"(0x400));
}

static void vertices(int run) {
    // RTPT changes IR0, and NCDT uses it.
    SETDATA(8, 0x400)
    SETDATA(0, 0x06000500 + run * 0x00050003)
    SETDATA(1, 0x0700 + run * 7)
    SETDATA(2, 0x05000400 + run * 0x00020007)
    SETDATA(3, 0x0600 + run * 5)
    SETDATA(4, 0x04000300 + run * 0x00030002)
    SETDATA(5, 0x0500 + run * 11)
}

// Runs a command at every gap. A word is good if it is what mfc2 gives long
// after the same command. Returns the runs where all three are, and the
// smallest and largest time beyond that of the nop at each gap.
static int s_minWait[GAPS];
static int s_maxWait[GAPS];
static int s_old[3];
static int s_other[3];
static int test(const char *name, const blockFn *fns, volatile uint32_t *out) {
    int good = 0;
    for (int i = 0; i < 3; i++) s_old[i] = s_other[i] = 0;
    *(volatile uint32_t *)0xbf801124 = 0;
    for (int gap = 0; gap < GAPS; gap++) {
        s_minWait[gap] = 1000;
        s_maxWait[gap] = -1000;
        for (int run = 0; run < RUNS; run++) {
            uint32_t end[3];
            uint32_t word[3];
            vertices(run);
            int ticks = fns[gap](out);
            for (int i = 0; i < 3; i++) word[i] = out[i];
            for (int i = 0; i < 200; i++) __asm__ volatile("nop");
            __asm__ volatile("mfc2 %0, $25; mfc2 %1, $26; mfc2 %2, $27; nop; nop"
                             : "=r"(end[0]), "=r"(end[1]), "=r"(end[2]));
            int base = s_base[gap](out);
            int wait = ticks - base;
            // The nop leaves the old values, so they were in the registers.
            int ok = out[0] == OLD1 && out[1] == OLD2 && out[2] == OLD3;
            if (wait < s_minWait[gap]) s_minWait[gap] = wait;
            if (wait > s_maxWait[gap]) s_maxWait[gap] = wait;
            const uint32_t old[3] = {OLD1, OLD2, OLD3};
            for (int i = 0; i < 3; i++) {
                if (word[i] == end[i] && end[i] != old[i]) continue;
                ok = 0;
                if (word[i] == old[i]) s_old[i]++;
                else s_other[i]++;
            }
            good += ok;
            if (run < 2) {
                ramsyscall_printf("OBS %s to %08x gap %d run %d: stored %08x %08x %08x, end %08x %08x %08x, ticks %d, nop %d\n",
                                  name, (uint32_t)(uintptr_t)out, gap, run, word[0], word[1], word[2], end[0], end[1], end[2],
                                  ticks, base);
            }
        }
        ramsyscall_printf("OBS %s to %08x gap %d: wait %d to %d\n", name, (uint32_t)(uintptr_t)out, gap, s_minWait[gap],
                          s_maxWait[gap]);
    }
    ramsyscall_printf("OBS %s to %08x: good %d of %d, old %d %d %d, other %d %d %d\n", name, (uint32_t)(uintptr_t)out, good,
                      GAPS * RUNS, s_old[0], s_old[1], s_old[2], s_other[0], s_other[1], s_other[2]);
    return good;
}

static uint32_t s_ram[4];

static void checkWaits(const char *name, const blockFn *fns, int time) {
    test(name, fns, SCRATCH);
    for (int gap = 0; gap < GAPS; gap++) {
        int left = time - gap;
        int expected = left > 1 ? left : 0;
        int least = s_minWait[gap];
        int most = s_maxWait[gap];
        cester_assert_int_eq(expected, least);
        cester_assert_int_eq(expected, most);
    }
}

)

CESTER_BEFORE_ALL(gte_store_results,
    s_interruptsWereEnabled = enterCriticalSection();
    uint32_t sr;
    __asm__ volatile("mfc0 %0, $12" : "=r"(sr));
    sr |= 0x40000000;
    __asm__ volatile("mtc0 %0, $12; nop; nop" : : "r"(sr));
    setup();
)

CESTER_AFTER_ALL(gte_store_results,
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(mvmva_scratchpad, gte_store_results,
    int good = test("mvmva", s_mvmva, SCRATCH);
    cester_assert_int_eq(GAPS * RUNS, good);
)
CESTER_TEST(mvmva_ram, gte_store_results,
    int good = test("mvmva", s_mvmva, s_ram);
    cester_assert_int_eq(GAPS * RUNS, good);
)
CESTER_TEST(rtpt_scratchpad, gte_store_results,
    int good = test("rtpt", s_rtpt, SCRATCH);
    cester_assert_int_eq(GAPS * RUNS, good);
)
CESTER_TEST(ncdt_scratchpad, gte_store_results,
    int good = test("ncdt", s_ncdt, SCRATCH);
    cester_assert_int_eq(GAPS * RUNS, good);
)

// The times are those of tests/gte/timing.
CESTER_MAYBE_TEST(mvmva_wait, gte_store_results, checkWaits("mvmva", s_mvmva, 8);)
CESTER_MAYBE_TEST(rtpt_wait, gte_store_results, checkWaits("rtpt", s_rtpt, 23);)
CESTER_MAYBE_TEST(ncdt_wait, gte_store_results, checkWaits("ncdt", s_ncdt, 44);)
CESTER_MAYBE_TEST(op_wait, gte_store_results, checkWaits("op", s_op, 6);)
CESTER_MAYBE_TEST(sqr_wait, gte_store_results, checkWaits("sqr", s_sqr, 5);)
