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
 * Timer interrupts, the compare rules around COUNT and MODE writes, and the
 * blanking gates. Everything runs on all three timers unless the case says so.
 */

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "irq-modes.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

#define NEAR(value, want, slack) do { \
    cester_assert_cmp((int)(value), >=, (int)(want) - (int)(slack)); \
    cester_assert_cmp((int)(value), <=, (int)(want) + (int)(slack)); \
} while (0)

/* A target of 1000 with reset repeats every 1002 cycles. */
#define PERIOD 1002
#define HIT (TM_RESET_TARGET | TM_IRQ_TARGET)

CESTER_BODY(
static int s_interruptsWereEnabled;
)

CESTER_BEFORE_ALL(irq_modes,
    s_interruptsWereEnabled = enterCriticalSection();
    IMASK = 0;
    IREG = 0;
)

CESTER_AFTER_ALL(irq_modes,
    for (int n = 0; n < 3; n++) COUNTERS[n].mode = 0;
    IREG = 0;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

/* Bit 4 raises one interrupt per target hit, on I_STAT bit 4, 5 or 6. */
CESTER_MAYBE_TEST(target_irq_every_hit, irq_modes,
    for (int n = 0; n < 3; n++) {
        struct Seen off = runTimer("target-off", n, 1000, TM_RESET_TARGET | TM_IRQ_REPEAT, 100 * PERIOD);
        struct Seen on = runTimer("target", n, 1000, HIT | TM_IRQ_REPEAT, 1000 * PERIOD);
        cester_assert_uint_eq(0, off.irqs);
        cester_assert_cmp(off.targets, >, 50);
        NEAR(on.irqs, 1000, 1);
        cester_assert_uint_eq(0, on.otherTimers);
    }
)

/* Bit 5 raises one per wrap, and none when the target reset keeps the count below FFFFh. */
CESTER_TEST(overflow_irq_every_wrap, irq_modes,
    for (int n = 0; n < 3; n++) {
        struct Seen wrap = runTimer("overflow", n, 1000, TM_IRQ_OVERFLOW | TM_IRQ_REPEAT, 20 * 65536 + 500);
        struct Seen below = runTimer("overflow-below", n, 1000, TM_RESET_TARGET | TM_IRQ_OVERFLOW | TM_IRQ_REPEAT, 200000);
        NEAR(wrap.irqs, 20, 1);
        cester_assert_uint_eq(0, wrap.otherTimers);
        cester_assert_uint_eq(0, below.irqs);
    }
)

/* Toggle mode interrupts on every second hit, when bit 10 goes from 1 to 0. */
CESTER_MAYBE_TEST(toggle_irq_every_second_hit, irq_modes,
    for (int n = 0; n < 3; n++) {
        struct Seen target = runTimer("toggle", n, 1000, HIT | TM_IRQ_REPEAT | TM_IRQ_TOGGLE, 1000 * PERIOD);
        struct Seen wrap = runTimer("toggle-overflow", n, 1000, TM_IRQ_OVERFLOW | TM_IRQ_REPEAT | TM_IRQ_TOGGLE, 20 * 65536 + 500);
        NEAR(target.irqs, 500, 1);
        NEAR(wrap.irqs, 10, 1);
    }
)

/* One-shot: the counter goes on, the interrupt does not come back by itself or for a target write. */
CESTER_MAYBE_TEST(one_shot_irq_once, irq_modes,
    for (int n = 0; n < 3; n++) {
        struct Seen first = runTimer("one-shot", n, 1000, HIT, 100 * PERIOD);
        IREG = 0;
        COUNTERS[n].target = 900;
        struct Seen later = watchTimer(n, 100 * PERIOD);
        cester_assert_uint_eq(1, first.irqs);
        cester_assert_uint_eq(0, later.irqs);
        cester_assert_cmp(later.targets, >, 50);
    }
)

/* A write to MODE arms it again, and so does a write to COUNT. */
CESTER_MAYBE_TEST(one_shot_rearmed_by_mode_or_count, irq_modes,
    for (int n = 0; n < 3; n++) {
        (void)runTimer("one-shot", n, 1000, HIT, 20 * PERIOD);
        IREG = 0;
        COUNTERS[n].value = 0;
        uint32_t atWrite = IREG & (0x10 << n);
        struct Seen count = watchTimer(n, 20 * PERIOD);
        IREG = 0;
        COUNTERS[n].mode = HIT;
        struct Seen mode = watchTimer(n, 20 * PERIOD);
        ramsyscall_printf("OBS rearm T%d COUNT write irqs=%d MODE write irqs=%d\n", n, count.irqs, mode.irqs);
        cester_assert_uint_eq(0, atWrite);
        cester_assert_uint_eq(1, count.irqs);
        cester_assert_uint_eq(1, mode.irqs);
    }
)

/* With both conditions enabled one-shot gives one interrupt in all, whichever condition is first. */
CESTER_MAYBE_TEST(one_shot_shared_by_both_conditions, irq_modes,
    for (int n = 0; n < 3; n++) {
        struct Seen repeat = runTimer("both-repeat", n, 1000, TM_IRQ_TARGET | TM_IRQ_OVERFLOW | TM_IRQ_REPEAT, 5 * 65536);
        struct Seen once = runTimer("both-once", n, 1000, TM_IRQ_TARGET | TM_IRQ_OVERFLOW, 5 * 65536);
        startTimer(n, 1000, TM_IRQ_TARGET | TM_IRQ_OVERFLOW);
        COUNTERS[n].value = 0x8000;
        struct Seen overflowFirst = watchTimer(n, 5 * 65536);
        NEAR(repeat.irqs, 10, 1);
        cester_assert_uint_eq(1, once.irqs);
        cester_assert_uint_eq(1, overflowFirst.irqs);
    }
)

/* Toggle with one-shot leaves bit 10 clear after the interrupt. Any MODE or COUNT write sets it again. */
CESTER_MAYBE_TEST(one_shot_toggle_leaves_bit10_low, irq_modes,
    for (int n = 0; n < 3; n++) {
        struct Seen s = runTimer("one-shot-toggle", n, 1000, HIT | TM_IRQ_TOGGLE, 20 * PERIOD);
        COUNTERS[n].target = 0xffff;
        uint32_t low = COUNTERS[n].mode & TM_IRQ_REQUEST;
        COUNTERS[n].value = 0;
        uint32_t afterCount = COUNTERS[n].mode & TM_IRQ_REQUEST;
        (void)runTimer("one-shot-toggle", n, 1000, HIT | TM_IRQ_TOGGLE, 20 * PERIOD);
        COUNTERS[n].target = 0xffff;
        uint32_t lowAgain = COUNTERS[n].mode & TM_IRQ_REQUEST;
        COUNTERS[n].mode = HIT | TM_IRQ_TOGGLE;
        uint32_t afterMode = COUNTERS[n].mode & TM_IRQ_REQUEST;
        cester_assert_uint_eq(1, s.irqs);
        cester_assert_uint_eq(0, low);
        cester_assert_uint_eq(TM_IRQ_REQUEST, afterCount);
        cester_assert_uint_eq(0, lowAgain);
        cester_assert_uint_eq(TM_IRQ_REQUEST, afterMode);
    }
)

/* Pulse mode holds bit 10 low for two cycles per interrupt, starting two cycles after the hit. */
CESTER_MAYBE_TEST(pulse_is_two_cycles, irq_modes,
    for (int n = 0; n < 3; n++) {
        for (int nops = 1; nops < 40; nops++) {
            uint16_t mode = readAfter(n, 16, HIT | TM_IRQ_REPEAT, -1, 0, nops, REG_MODE);
            /* the count reads 16 at 17 nops, and the period is 18 */
            uint32_t want = (nops - 17) % 18 == 2 || (nops - 17) % 18 == 3 ? 0 : TM_IRQ_REQUEST;
            cester_assert_uint_eq(want, mode & TM_IRQ_REQUEST);
        }
        cester_assert_uint_eq(16, readAfter(n, 16, HIT | TM_IRQ_REPEAT, -1, 0, 17, REG_COUNT));
    }
)

/* The target reset, cycle by cycle: T is reached, then two cycles of 0. Target 0 never leaves 0. */
CESTER_MAYBE_TEST(target_reset_waveform, irq_modes,
    for (int n = 0; n < 3; n++) {
        for (int target = 0; target < 5; target++) {
            for (int nops = 1; nops < 20; nops++) {
                int phase = nops % (target + 2);
                int want = target == 0 || phase == 0 ? 0 : phase - 1;
                cester_assert_int_eq(want, readAfter(n, target, TM_RESET_TARGET, -1, 0, nops, REG_COUNT));
            }
        }
    }
)

/* After a write to COUNT or MODE the count runs on from the written value with the same delay. */
CESTER_MAYBE_TEST(count_and_mode_write_start_alike, irq_modes,
    for (int n = 0; n < 3; n++) {
        for (int nops = 1; nops < 12; nops++) {
            cester_assert_int_eq(nops - 1, readAfter(n, 0xffff, 0, REG_MODE, 0, nops, REG_COUNT));
            cester_assert_int_eq(nops - 1, readAfter(n, 0xffff, 0, REG_COUNT, 0, nops, REG_COUNT));
            cester_assert_int_eq(0x100 + nops - 1, readAfter(n, 0xffff, 0, REG_COUNT, 0x100, nops, REG_COUNT));
        }
    }
)

/* A count above the target runs through FFFFh before the target applies. */
CESTER_TEST(count_above_target_wraps_first, irq_modes,
    static const uint16_t from[] = {0, 0x8000, 0x1001};
    for (int n = 0; n < 3; n++) {
        volatile struct Counter *ref = referenceFor(n);
        for (int i = 0; i < 3; i++) {
            uint32_t elapsed = 0;
            uint16_t first = 0;
            for (int pass = 0; pass < 2; pass++) {
                startTimer(n, 0x1000, TM_RESET_TARGET);
                COUNTERS[n].value = from[i];
                first = COUNTERS[n].value;
                uint16_t last = ref->value;
                elapsed = 0;
                while (elapsed < 200000 && !(COUNTERS[n].mode & TM_HIT_TARGET)) {
                    uint16_t now = ref->value;
                    elapsed += (uint16_t)(now - last);
                    last = now;
                }
            }
            ramsyscall_printf("OBS above T%d from=%04x first=%04x hit after %d\n", n, from[i], first, elapsed);
            NEAR(first, from[i], 20);
            NEAR(elapsed, (uint16_t)(0x1000 - from[i]), 120);
        }
    }
)

/* Bit 9 does nothing on timers 0 and 1, bit 8 nothing on timer 2. */
CESTER_TEST(other_clock_bit_ignored, irq_modes,
    for (int n = 0; n < 3; n++) {
        int count[4];
        for (int bits = 0; bits < 4; bits++) {
            for (int pass = 0; pass < 2; pass++) {
                startTimer(n, 0xffff, bits << 8);
                referenceFor(n)->mode = 0;
                while (referenceFor(n)->value < 60000) {}
                count[bits] = COUNTERS[n].value;
            }
        }
        ramsyscall_printf("OBS clock bits T%d: %d %d %d %d\n", n, count[0], count[1], count[2], count[3]);
        int other = n == 2 ? 1 : 2;
        int own = 3 - other;
        NEAR(count[0], 60000, 100);
        NEAR(count[other], count[0], 30);
        NEAR(count[3], count[own], 2);
        cester_assert_cmp(count[own], <, count[0] / 5);
    }
)

/* Bits 13-15 read 0 after ones are written, and bit 10 reads 1 after a write of 0. */
CESTER_MAYBE_TEST(mode_bits_after_write, irq_modes,
    for (int n = 0; n < 3; n++) {
        startTimer(n, 0x8000, 0);
        COUNTERS[n].mode = 0xe000;
        cester_assert_uint_eq(TM_IRQ_REQUEST, COUNTERS[n].mode & 0xe7ff);
        COUNTERS[n].mode = 0xffff;
        cester_assert_uint_eq(0x07ff, COUNTERS[n].mode & 0xe7ff);
        COUNTERS[n].mode = 0;
        cester_assert_uint_eq(TM_IRQ_REQUEST, COUNTERS[n].mode & 0xe7ff);
    }
)

/*
 * The gates, on the system clock. Blanking starts at the hblank tick of timer 1
 * or at I_STAT bit 0, and lasts as long as the GP1(06h) or GP1(07h) range is
 * not displayed. Modes 1 and 2 clear the count when blanking ENDS; mode 3 starts
 * counting there. A line is 3412.5 video cycles, 1.585 per CPU cycle.
 */
CESTER_BODY(
static struct Gate s_gate[4];

static int watchGates(int n, uint32_t until) {
    for (int m = 0; m < 4; m++) {
        struct Gate *g = &s_gate[m];
        if (!watchGate(n, TM_SYNC_EN | TM_SYNC_MODE(m), until, g)) return 0;
        ramsyscall_printf("OBS gate T%d mode %d: early=%d still=%d resume=%d drop=%d before=%d after=%d\n", n, m, g->early,
                          (int)g->stillAt, (int)g->resumeAt, (int)g->dropAt, g->before, g->after);
    }
    return 1;
}
)

#define CHECK_GATES(blank, slack) do { \
    /* 0: stands still from the start of blanking to its end */ \
    cester_assert_cmp(s_gate[0].stillAt, <, 200); \
    NEAR(s_gate[0].resumeAt, blank, slack); \
    cester_assert_uint_eq(NEVER, s_gate[0].dropAt); \
    /* 1: counts through blanking, cleared at its end */ \
    cester_assert_uint_eq(NEVER, s_gate[1].stillAt); \
    NEAR(s_gate[1].dropAt, blank, slack); \
    cester_assert_cmp(s_gate[1].after, >, 200); \
    /* 2: counts from 0 during blanking, cleared at its end, then stays 0 */ \
    cester_assert_cmp(s_gate[2].early, <, 200); \
    NEAR(s_gate[2].dropAt, blank, slack); \
    NEAR(s_gate[2].before, (blank) & 0xffff, slack); \
    cester_assert_uint_eq(0, s_gate[2].after); \
    /* 3: 0 until the end of blanking, then free */ \
    cester_assert_uint_eq(0, s_gate[3].early); \
    NEAR(s_gate[3].resumeAt, blank, slack); \
    cester_assert_uint_eq(NEVER, s_gate[3].dropAt); \
} while (0)

/* (3412.5 - 2560) / 1.585 */
CESTER_MAYBE_TEST(hblank_gates, irq_modes,
    setVideo(0x260, 0xc60, 0x10, 0x100);
    cester_assert_true(watchGates(0, 1900));
    CHECK_GATES(538, 90);
)

/* (3412.5 - 1024) / 1.585 */
CESTER_MAYBE_TEST(hblank_gates_follow_horizontal_range, irq_modes,
    setVideo(0x400, 0x800, 0x10, 0x100);
    int seen = watchGates(0, 1900);
    setVideo(0x260, 0xc60, 0x10, 0x100);
    cester_assert_true(seen);
    CHECK_GATES(1507, 90);
)

/* 263 - 240 lines */
CESTER_MAYBE_TEST(vblank_gates, irq_modes,
    setVideo(0x260, 0xc60, 0x10, 0x100);
    cester_assert_true(watchGates(1, 60000));
    CHECK_GATES(49508, 700);
)

/* 263 - 210 lines */
CESTER_MAYBE_TEST(vblank_gates_follow_vertical_range, irq_modes,
    setVideo(0x260, 0xc60, 0x20, 0xf2);
    int seen = watchGates(1, 150000);
    setVideo(0x260, 0xc60, 0x10, 0x100);
    cester_assert_true(seen);
    CHECK_GATES(114085, 1400);
)
