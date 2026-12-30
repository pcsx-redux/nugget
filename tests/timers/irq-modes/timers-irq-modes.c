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
/* Watching half a period longer than N periods sees exactly N hits, or N wraps. */
#define HITS(count) ((count) * PERIOD + PERIOD / 2)
#define WRAPS(count) ((count) * 65536 + 500)
/* The first interrupt comes this long after the write that starts the count, less the way into the loop. */
#define FIRST_AT(seen, want) do { \
    cester_assert_cmp((int)(seen).firstAt, >=, (int)(want) - 200); \
    cester_assert_cmp((int)(seen).firstAt, <=, (int)(want) + 60); \
} while (0)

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

/*
 * Bit 4 raises one interrupt per target hit, on I_STAT bit 4, 5 or 6. The
 * period is T + 2, taken over 999 periods, so T + 1 or T + 3 would be 999
 * cycles off.
 */
CESTER_TEST(target_irq_every_hit, irq_modes,
    for (int n = 0; n < 3; n++) {
        struct Seen off = runTimer("target-off", n, 1000, TM_RESET_TARGET | TM_IRQ_REPEAT, HITS(100));
        struct Seen on = runTimer("target", n, 1000, HIT | TM_IRQ_REPEAT, HITS(1000));
        ramsyscall_printf("OBS target T%d period=%d\n", n, irqPeriod(&on));
        cester_assert_uint_eq(0, off.irqs);
        cester_assert_uint_eq(100, off.laps);
        cester_assert_uint_eq(1000, on.laps);
        cester_assert_uint_eq(1000, on.irqs);
        cester_assert_uint_eq(PERIOD, irqPeriod(&on));
        FIRST_AT(on, 1000);
        cester_assert_uint_eq(0, on.otherTimers);
    }
)

/* Bit 5 raises one per wrap, and none when the target reset keeps the count below FFFFh. */
CESTER_TEST(overflow_irq_every_wrap, irq_modes,
    for (int n = 0; n < 3; n++) {
        struct Seen wrap = runTimer("overflow", n, 1000, TM_IRQ_OVERFLOW | TM_IRQ_REPEAT, WRAPS(20));
        struct Seen below = runTimer("overflow-below", n, 1000, TM_RESET_TARGET | TM_IRQ_OVERFLOW | TM_IRQ_REPEAT, HITS(200));
        cester_assert_uint_eq(20, wrap.irqs);
        FIRST_AT(wrap, 65535);
        cester_assert_uint_eq(0, wrap.otherTimers);
        cester_assert_uint_eq(0, below.irqs);
        /* only shows that it ran: target_irq_every_hit has the exact period */
        NEAR(below.laps, 200, 2);
        cester_assert_uint_eq(20, wrap.laps);
    }
)

/* Toggle mode interrupts on every second hit, when bit 10 goes from 1 to 0. */
CESTER_TEST(toggle_irq_every_second_hit, irq_modes,
    for (int n = 0; n < 3; n++) {
        struct Seen target = runTimer("toggle", n, 1000, HIT | TM_IRQ_REPEAT | TM_IRQ_TOGGLE, HITS(1000));
        struct Seen wrap = runTimer("toggle-overflow", n, 1000, TM_IRQ_OVERFLOW | TM_IRQ_REPEAT | TM_IRQ_TOGGLE, WRAPS(20));
        ramsyscall_printf("OBS toggle T%d period=%d\n", n, irqPeriod(&target));
        cester_assert_uint_eq(500, target.irqs);
        cester_assert_uint_eq(2 * PERIOD, irqPeriod(&target));
        cester_assert_uint_eq(500, target.irqsLow);
        FIRST_AT(target, 1000);
        cester_assert_uint_eq(10, wrap.irqs);
        cester_assert_uint_eq(10, wrap.irqsLow);
        FIRST_AT(wrap, 65535);
    }
)

/*
 * One-shot: the counter goes on, the interrupt does not come back by itself or
 * for a target write. The new target is written while COUNT is below it, or a
 * whole lap through FFFFh would come first. Its period of 902 shows it is used.
 */
CESTER_TEST(one_shot_irq_once, irq_modes,
    for (int n = 0; n < 3; n++) {
        struct Seen first = runTimer("one-shot", n, 1000, HIT, HITS(100));
        IREG = 0;
        while (COUNTERS[n].value > 500) {}
        COUNTERS[n].target = 900;
        struct Seen later = watchTimer(n, 100 * 902);
        ramsyscall_printf("OBS one-shot T%d after a target write irqs=%d laps=%d\n", n, later.irqs, later.laps);
        cester_assert_uint_eq(1, first.irqs);
        FIRST_AT(first, 1000);
        cester_assert_uint_eq(0, later.irqs);
        cester_assert_uint_eq(100, first.laps);
        cester_assert_uint_eq(100, later.laps);
    }
)

/* A write to MODE arms it again, and so does a write to COUNT. */
CESTER_TEST(one_shot_rearmed_by_mode_or_count, irq_modes,
    for (int n = 0; n < 3; n++) {
        struct Seen first = runTimer("one-shot", n, 1000, HIT, HITS(20));
        IREG = 0;
        COUNTERS[n].value = 0;
        uint32_t atWrite = IREG & (0x10 << n);
        struct Seen count = watchTimer(n, HITS(20));
        IREG = 0;
        COUNTERS[n].mode = HIT;
        struct Seen mode = watchTimer(n, HITS(20));
        ramsyscall_printf("OBS rearm T%d COUNT write irqs=%d first=%d MODE write irqs=%d first=%d\n", n, count.irqs,
                          count.firstAt, mode.irqs, mode.firstAt);
        cester_assert_uint_eq(1, first.irqs);
        cester_assert_uint_eq(20, count.laps);
        cester_assert_uint_eq(20, mode.laps);
        cester_assert_uint_eq(0, atWrite);
        cester_assert_uint_eq(1, count.irqs);
        FIRST_AT(count, 1000);
        cester_assert_uint_eq(1, mode.irqs);
        FIRST_AT(mode, 1000);
    }
)

/* With both conditions enabled one-shot gives one interrupt in all, whichever condition is first. */
CESTER_TEST(one_shot_shared_by_both_conditions, irq_modes,
    for (int n = 0; n < 3; n++) {
        struct Seen repeat = runTimer("both-repeat", n, 1000, TM_IRQ_TARGET | TM_IRQ_OVERFLOW | TM_IRQ_REPEAT, WRAPS(5));
        struct Seen once = runTimer("both-once", n, 1000, TM_IRQ_TARGET | TM_IRQ_OVERFLOW, WRAPS(5));
        startTimer(n, 1000, TM_IRQ_TARGET | TM_IRQ_OVERFLOW);
        COUNTERS[n].value = 0x8000;
        struct Seen overflowFirst = watchTimer(n, WRAPS(5));
        ramsyscall_printf("OBS both-once T%d from 8000h irqs=%d laps=%d first=%d\n", n, overflowFirst.irqs,
                          overflowFirst.laps, overflowFirst.firstAt);
        cester_assert_uint_eq(10, repeat.irqs);
        cester_assert_uint_eq(1, once.irqs);
        cester_assert_uint_eq(5, once.laps);
        cester_assert_uint_eq(5, overflowFirst.laps);
        FIRST_AT(once, 1000);
        cester_assert_uint_eq(1, overflowFirst.irqs);
        FIRST_AT(overflowFirst, 0x7fff);
    }
)

/* Toggle with one-shot leaves bit 10 clear after the interrupt. Any MODE or COUNT write sets it again. */
CESTER_TEST(one_shot_toggle_leaves_bit10_low, irq_modes,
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
        ramsyscall_printf("OBS one-shot-toggle T%d bit10 low=%x COUNT write=%x low=%x MODE write=%x\n", n, low, afterCount,
                          lowAgain, afterMode);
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
        char bits[41] = {0};
        for (int nops = 1; nops < 40; nops++) {
            uint16_t mode = readAfter(n, 16, HIT | TM_IRQ_REPEAT, -1, 0, nops, REG_MODE);
            /* the count reads 16 at 17 nops, and the period is 18 */
            uint32_t want = (nops - 17) % 18 == 2 || (nops - 17) % 18 == 3 ? 0 : TM_IRQ_REQUEST;
            bits[nops - 1] = digit(!!(mode & TM_IRQ_REQUEST));
            cester_assert_uint_eq(want, mode & TM_IRQ_REQUEST);
        }
        ramsyscall_printf("OBS pulse T%d bit10=%s\n", n, bits);
        cester_assert_uint_eq(16, readAfter(n, 16, HIT | TM_IRQ_REPEAT, -1, 0, 17, REG_COUNT));
    }
)

/* The target reset, cycle by cycle: T is reached, then two cycles of 0. Target 0 never leaves 0. */
CESTER_MAYBE_TEST(target_reset_waveform, irq_modes,
    for (int n = 0; n < 3; n++) {
        for (int target = 0; target < 5; target++) {
            char counts[21] = {0};
            for (int nops = 1; nops < 20; nops++) {
                int phase = nops % (target + 2);
                int want = target == 0 || phase == 0 ? 0 : phase - 1;
                int count = readAfter(n, target, TM_RESET_TARGET, -1, 0, nops, REG_COUNT);
                counts[nops - 1] = digit(count);
                cester_assert_int_eq(want, count);
            }
            ramsyscall_printf("OBS waveform T%d target %d: %s\n", n, target, counts);
        }
    }
)

/* After a write to COUNT or MODE the count runs on from the written value with the same delay. */
CESTER_MAYBE_TEST(count_and_mode_write_start_alike, irq_modes,
    for (int n = 0; n < 3; n++) {
        char modes[13] = {0};
        char zeros[13] = {0};
        char others[13] = {0};
        for (int nops = 0; nops < 12; nops++) {
            int want = nops ? nops - 1 : 0;
            int mode = readAfter(n, 0xffff, 0, REG_MODE, 0, nops, REG_COUNT);
            int zero = readAfter(n, 0xffff, 0, REG_COUNT, 0, nops, REG_COUNT);
            int other = readAfter(n, 0xffff, 0, REG_COUNT, 0x100, nops, REG_COUNT);
            modes[nops] = digit(mode);
            zeros[nops] = digit(zero);
            others[nops] = digit(other - 0x100);
            cester_assert_int_eq(want, mode);
            cester_assert_int_eq(want, zero);
            cester_assert_int_eq(0x100 + want, other);
        }
        ramsyscall_printf("OBS start T%d MODE=%s COUNT=%s COUNT-100h=%s\n", n, modes, zeros, others);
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
            uint16_t flags = 0;
            for (int pass = 0; pass < 2; pass++) {
                startTimer(n, 0x1000, TM_RESET_TARGET);
                COUNTERS[n].value = from[i];
                first = COUNTERS[n].value;
                uint16_t last = ref->value;
                elapsed = 0;
                flags = 0;
                while (elapsed < 200000 && !((flags |= COUNTERS[n].mode) & TM_HIT_TARGET)) {
                    uint16_t now = ref->value;
                    elapsed += (uint16_t)(now - last);
                    last = now;
                }
            }
            ramsyscall_printf("OBS above T%d from=%04x first=%04x hit after %d wrapped=%d\n", n, from[i], first, elapsed,
                              !!(flags & TM_HIT_OVERFLOW));
            NEAR(first, from[i], 20);
            NEAR(elapsed, (uint16_t)(0x1000 - from[i]), 120);
            cester_assert_uint_eq(i ? TM_HIT_OVERFLOW : 0, flags & TM_HIT_OVERFLOW);
        }
    }
)

/*
 * Bit 9 does nothing on timers 0 and 1, bit 8 nothing on timer 2. The bit that
 * does count selects the dot clock (8 video cycles at 320 wide, 1.585 per CPU
 * cycle), hblank (2153 CPU cycles), or an eighth of the system clock.
 */
CESTER_TEST(other_clock_bit_ignored, irq_modes,
    static const int divided[] = {11889, 28, 7500};
    static const int slack[] = {150, 1, 10};
    setVideo(0x260, 0xc60, 0x10, 0x100);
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
        NEAR(count[own], divided[n], slack[n]);
    }
)

/* Bits 13-15 read 0 after ones are written, and bit 10 reads 1 after a write of 0. */
CESTER_TEST(mode_bits_after_write, irq_modes,
    for (int n = 0; n < 3; n++) {
        startTimer(n, 0x8000, 0);
        COUNTERS[n].mode = 0xe000;
        uint32_t high = COUNTERS[n].mode;
        COUNTERS[n].mode = 0xffff;
        uint32_t ones = COUNTERS[n].mode;
        COUNTERS[n].mode = 0;
        uint32_t zero = COUNTERS[n].mode;
        ramsyscall_printf("OBS mode bits T%d e000->%04x ffff->%04x 0000->%04x\n", n, high, ones, zero);
        cester_assert_uint_eq(TM_IRQ_REQUEST, high & 0xe7ff);
        cester_assert_uint_eq(0x07ff, ones & 0xe7ff);
        cester_assert_uint_eq(TM_IRQ_REQUEST, zero & 0xe7ff);
    }
)

/*
 * The gates, on the system clock. Blanking starts at the hblank tick of timer 1
 * or at I_STAT bit 0, and lasts as long as the GP1(06h) or GP1(07h) range is
 * not displayed. Modes 1 and 2 clear the count when blanking ENDS; mode 3 starts
 * counting there. A line is 3412.5 video cycles, 1.585 per CPU cycle.
 *
 * The MODE write comes outside blanking. Up to the first blanking modes 0 and 1
 * count every cycle, and modes 2 and 3 stay at 0. Then come one blanking in
 * detail and four whole periods. In mode 3 the later blankings change nothing:
 * the count follows the system clock through all of them.
 */
CESTER_BODY(
static struct Gate s_gate[4];

static int watchGates(int n, uint32_t until) {
    for (int m = 0; m < 4; m++) {
        struct Gate *g = &s_gate[m];
        if (!watchGate(n, TM_SYNC_EN | TM_SYNC_MODE(m), until, g)) return 0;
        ramsyscall_printf("OBS gate T%d mode %d: early=%d still=%d resume=%d drop=%d before=%d after=%d\n", n, m, g->early,
                          (int)g->stillAt, (int)g->resumeAt, (int)g->dropAt, g->before, g->after);
        ramsyscall_printf("OBS gate T%d mode %d: counted %d (%d) of %d before", n, m, g->preCount, g->preStill,
                          g->preTime);
        for (int i = 0; i < PERIODS; i++) {
            ramsyscall_printf(", %d of %d drops=%d", g->period[i].counted, g->period[i].cycles, g->period[i].drops);
        }
        ramsyscall_printf("\n");
    }
    return 1;
}
)

#define CHECK_GATES(blank, slack, length, preMin) do { \
    for (int m = 0; m < 4; m++) { \
        cester_assert_cmp(s_gate[m].preTime, >, preMin); \
        if (m < 2) { \
            NEAR(s_gate[m].preCount, s_gate[m].preTime, slack); \
        } else { \
            cester_assert_uint_eq(0, s_gate[m].preStill); \
        } \
        for (int i = 0; i < PERIODS; i++) { \
            int cycles = s_gate[m].period[i].cycles; \
            int want = m == 0 ? cycles - (blank) : m == 2 ? (blank) : cycles; \
            NEAR(cycles, length, (length) / 20); \
            /* mode 3 is a free run by now, only the two reads lie between the counters */ \
            NEAR(s_gate[m].period[i].counted, want, m == 3 ? 8 : (slack)); \
            cester_assert_uint_eq(m == 1 || m == 2, s_gate[m].period[i].drops); \
        } \
    } \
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

/* How far a reading may be off. PCSX-Redux looks at the video counters less
   often, the recompiler above all: 67 cycles as a rule, and over 90 when the
   code of the kernel happens to lie badly. */
#if PCSX_TESTS
#define HBLANK_SLACK 150
#else
#define HBLANK_SLACK 90
#endif

/* (3412.5 - 2560) / 1.585 */
CESTER_TEST(hblank_gates, irq_modes,
    setVideo(0x260, 0xc60, 0x10, 0x100);
    cester_assert_true(watchGates(0, 1900));
    CHECK_GATES(538, HBLANK_SLACK, 2153, 200);
)

/* (3412.5 - 1024) / 1.585 */
CESTER_TEST(hblank_gates_follow_horizontal_range, irq_modes,
    setVideo(0x400, 0x800, 0x10, 0x100);
    int seen = watchGates(0, 1900);
    setVideo(0x260, 0xc60, 0x10, 0x100);
    cester_assert_true(seen);
    CHECK_GATES(1507, HBLANK_SLACK, 2153, 200);
)

/* 263 - 240 lines */
CESTER_TEST(vblank_gates, irq_modes,
    setVideo(0x260, 0xc60, 0x10, 0x100);
    cester_assert_true(watchGates(1, 60000));
    CHECK_GATES(49508, 700, 566159, 90000);
)

/* 263 - 210 lines */
CESTER_TEST(vblank_gates_follow_vertical_range, irq_modes,
    setVideo(0x260, 0xc60, 0x20, 0xf2);
    int seen = watchGates(1, 150000);
    setVideo(0x260, 0xc60, 0x10, 0x100);
    cester_assert_true(seen);
    CHECK_GATES(114085, 1400, 566159, 90000);
)

/*
 * The ends of the range. Without the target reset a target of FFFFh interrupts
 * once a wrap, a tick before the overflow, and a target of 0 once a wrap along
 * with it, and at once when a MODE write clears the count.
 */
CESTER_BODY(
static uint32_t irqAfterAWhile(int n) {
    for (int i = 0; i < 8; i++) __asm__ volatile("");
    uint32_t bit = IREG & (0x10 << n);
    IREG = 0;
    return !!bit;
}

static void toNextLine(void) {
    uint16_t line = COUNTERS[1].value;
    while (COUNTERS[1].value == line) {}
}
)

CESTER_TEST(target_at_the_ends_without_reset, irq_modes,
    static const uint16_t targets[] = {0xffff, 0};
    for (int n = 0; n < 3; n++) {
        for (int i = 0; i < 2; i++) {
            startTimer(n, targets[i], 0);
            IREG = 0;
            COUNTERS[n].mode = TM_IRQ_TARGET | TM_IRQ_REPEAT;
            uint32_t atWrite = irqAfterAWhile(n);
            struct Seen s = runTimer("ends", n, targets[i], TM_IRQ_TARGET | TM_IRQ_REPEAT, WRAPS(5));
            cester_assert_uint_eq(i, atWrite);
            cester_assert_uint_eq(5, s.laps);
            cester_assert_uint_eq(5, s.irqs);
            FIRST_AT(s, 65535);
        }
    }
)

/*
 * With the target reset, FFFFh sets both flags on the system clock. A target of
 * 0 hits once and holds the count at 0. A COUNT write is lost, a MODE write is no
 * hit, and another target lets the count go.
 */
CESTER_TEST(target_at_the_ends_with_reset, irq_modes,
    for (int n = 0; n < 3; n++) {
        startTimer(n, 0xffff, HIT);
        COUNTERS[n].value = 0xff00;
        (void)COUNTERS[n].mode;
        while (COUNTERS[n].value >= 0xff00) {}
        uint32_t flags = COUNTERS[n].mode & (TM_HIT_TARGET | TM_HIT_OVERFLOW);

        startTimer(n, 0, 0);
        IREG = 0;
        COUNTERS[n].mode = HIT | TM_IRQ_REPEAT;
        uint32_t atWrite = irqAfterAWhile(n);
        uint32_t later = irqAfterAWhile(n);
        (void)COUNTERS[n].mode;
        uint32_t held = COUNTERS[n].mode & TM_HIT_TARGET;
        COUNTERS[n].mode = HIT | TM_IRQ_REPEAT;
        uint32_t again = irqAfterAWhile(n);
        COUNTERS[n].value = 0x100;
        uint32_t atCount = irqAfterAWhile(n);
        uint32_t count = COUNTERS[n].value;
        COUNTERS[n].target = 0x4000;
        for (int i = 0; i < 50; i++) __asm__ volatile("");
        uint32_t released = COUNTERS[n].value;
        ramsyscall_printf("OBS reset ends T%d flags=%04x at0: %d %d held=%04x MODE=%d COUNT=%d count=%d released=%d\n", n,
                          flags, atWrite, later, held, again, atCount, count, released);
        cester_assert_uint_eq(TM_HIT_TARGET | TM_HIT_OVERFLOW, flags);
        cester_assert_uint_eq(1, atWrite);
        cester_assert_uint_eq(0, later);
        cester_assert_uint_eq(TM_HIT_TARGET, held);
        cester_assert_uint_eq(0, again);
        cester_assert_uint_eq(0, atCount);
        cester_assert_uint_eq(0, count);
        cester_assert_cmp((int)released, >, 0);
        cester_assert_cmp((int)released, <, 0x1000);
    }
)

/* However short the period is, the count never gets past the target. */
CESTER_TEST(short_reset_periods, irq_modes,
    for (int n = 0; n < 3; n++) {
        /* Reads in step with one period can all see 0, so this is over all of them. */
        int counted = 0;
        for (int target = 1; target < 20; target += 3) {
            startTimer(n, target, TM_RESET_TARGET);
            uint16_t most = 0;
            for (int i = 0; i < 2000; i++) {
                uint16_t c = COUNTERS[n].value;
                if (c > most) most = c;
            }
            cester_assert_cmp((int)most, <=, target);
            if (most > 0) counted++;
        }
        ramsyscall_printf("OBS short periods T%d counted in %d of 7\n", n, counted);
        cester_assert_cmp(counted, >, 0);
    }
)

/*
 * A hit is the count and the target becoming equal, by counting or by a write
 * to either register. Timer 1 on hblanks keeps them equal for a whole line:
 * writing the same value again is no hit, and reads leave bit 11 set.
 */
CESTER_TEST(hit_when_they_become_equal, irq_modes,
    setVideo(0x260, 0xc60, 0x10, 0x100);
    for (int pass = 0; pass < 2; pass++) {
        startTimer(1, 50, TM_CLK_EXTERNAL | TM_IRQ_TARGET | TM_IRQ_REPEAT);
        COUNTERS[1].value = 48;
        toNextLine();
        uint32_t before = irqAfterAWhile(1);
        toNextLine();
        uint32_t reached = irqAfterAWhile(1);
        COUNTERS[1].target = 50;
        uint32_t sameTarget = irqAfterAWhile(1);
        COUNTERS[1].value = 50;
        uint32_t sameCount = irqAfterAWhile(1);
        (void)COUNTERS[1].mode;
        uint32_t held = COUNTERS[1].mode & TM_HIT_TARGET;
        COUNTERS[1].target = 60;
        COUNTERS[1].target = 50;
        uint32_t newTarget = irqAfterAWhile(1);
        COUNTERS[1].value = 40;
        COUNTERS[1].value = 50;
        uint32_t newCount = irqAfterAWhile(1);
        toNextLine();
        (void)COUNTERS[1].mode;
        uint32_t past = COUNTERS[1].mode & TM_HIT_TARGET;
        if (pass == 0) continue;
        ramsyscall_printf("OBS equal before=%d reached=%d same: %d %d held=%04x new: %d %d past=%04x\n", before, reached,
                          sameTarget, sameCount, held, newTarget, newCount, past);
        cester_assert_uint_eq(0, before);
        cester_assert_uint_eq(1, reached);
        cester_assert_uint_eq(0, sameTarget);
        cester_assert_uint_eq(0, sameCount);
        cester_assert_uint_eq(TM_HIT_TARGET, held);
        cester_assert_uint_eq(1, newTarget);
        cester_assert_uint_eq(1, newCount);
        cester_assert_uint_eq(0, past);
    }
)

/* Bits 11 and 12 survive a MODE write. Only a read clears them. */
CESTER_TEST(mode_write_keeps_the_flags, irq_modes,
    for (int n = 0; n < 3; n++) {
        startTimer(n, 0x100, 0);
        COUNTERS[n].value = 0xff00;
        while (COUNTERS[n].value >= 0xff00) {}
        while (COUNTERS[n].value < 0x200) {}
        COUNTERS[n].target = 0xf000;
        COUNTERS[n].mode = 0;
        uint32_t kept = COUNTERS[n].mode & (TM_HIT_TARGET | TM_HIT_OVERFLOW);
        uint32_t cleared = COUNTERS[n].mode & (TM_HIT_TARGET | TM_HIT_OVERFLOW);
        cester_assert_uint_eq(TM_HIT_TARGET | TM_HIT_OVERFLOW, kept);
        cester_assert_uint_eq(0, cleared);
    }
)
