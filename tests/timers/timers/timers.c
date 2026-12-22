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

#include "common/hardware/counters.h"
#include "common/hardware/gpu.h"
#include "common/hardware/hwregs.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

#define BUSY_WAIT(n) do { for (int _bw = (n); _bw > 0; _bw--) __asm__ volatile(""); } while(0)

CESTER_BODY(
static int s_interruptsWereEnabled;
)

CESTER_BEFORE_ALL(timer_tests,
    s_interruptsWereEnabled = enterCriticalSection();
    IMASK = 0;
    IREG = 0;
)

CESTER_AFTER_ALL(timer_tests,
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_BODY(
static void waitVSync(void) {
    while (!(GPU_STATUS & 0x80000000)) __asm__ volatile("");
    while (GPU_STATUS & 0x80000000) __asm__ volatile("");
}
)

/* =================================================================
 * Target reset: counter reaches target value, then resets.
 * The target value IS briefly visible on reads.
 * With target=N, reset-on-target: counter counts 0..N, then resets.
 * The hit-target flag (bit 11) should be set after target is reached.
 * ================================================================= */
CESTER_TEST(timerTargetResetHitsTarget, timer_tests,
    COUNTERS[2].target = 0x0010;
    COUNTERS[2].mode = TM_RESET_TARGET;
    BUSY_WAIT(500);

    uint16_t mode = COUNTERS[2].mode;
    /* Hit-target flag should be set after counter reached target */
    cester_assert_cmp((int)(mode & TM_HIT_TARGET), !=, 0);
)

/* Counter with reset-on-target should not overflow (bit 12 stays clear)
 * if target is well below 0xFFFF. */
CESTER_TEST(timerTargetResetNoOverflow, timer_tests,
    COUNTERS[2].target = 0x0010;
    COUNTERS[2].mode = TM_RESET_TARGET;
    BUSY_WAIT(500);

    uint16_t mode = COUNTERS[2].mode;
    /* Overflow flag should NOT be set - counter resets at target */
    cester_assert_int_eq(0, (int)(mode & TM_HIT_OVERFLOW));
)

/* =================================================================
 * Sysclock/8 divider ratio.
 * Run both clock modes with same delay, ratio should be ~8.
 * ================================================================= */
CESTER_TEST(timerSysclockDiv8Ratio, timer_tests,
    /* Use a short delay to avoid 16-bit counter wrap on sysclock.
     * At ~33MHz sysclock, 1000 loop iters ~ a few thousand counts. */

    /* Sysclock/8 mode first (slower, won't wrap) */
    COUNTERS[2].target = 0xFFFF;
    COUNTERS[2].mode = TM_CLK_DIV8;
    BUSY_WAIT(1000);
    uint16_t div8_val = COUNTERS[2].value;

    /* Sysclock mode */
    COUNTERS[2].target = 0xFFFF;
    COUNTERS[2].mode = 0;
    BUSY_WAIT(1000);
    uint16_t sys_val = COUNTERS[2].value;

    /* Ratio should be close to 8 (allow 6-10 for measurement jitter) */
    int ratio = sys_val / (div8_val ? div8_val : 1);
    cester_assert_cmp(ratio, >=, 6);
    cester_assert_cmp(ratio, <=, 10);
)

/* =================================================================
 * Mode write resets counter to 0.
 * ================================================================= */
CESTER_TEST(timerModeWriteResetsCounter, timer_tests,
    /* Warmup pass to prime icache */
    COUNTERS[2].mode = 0;
    COUNTERS[2].target = 0xFFFF;
    BUSY_WAIT(50000);
    (void)COUNTERS[2].value;
    COUNTERS[2].mode = 0;
    (void)COUNTERS[2].value;

    /* Real measurement */
    COUNTERS[2].mode = 0;
    COUNTERS[2].target = 0xFFFF;
    BUSY_WAIT(50000);

    uint16_t before = COUNTERS[2].value;
    cester_assert_cmp((int)before, >, 0);

    /* Write mode - should reset to 0 */
    COUNTERS[2].mode = 0;
    int after = COUNTERS[2].value;

    /* Counter restarts immediately after reset, so a few ticks
     * may elapse before the read. Allow small tolerance. */
    cester_assert_cmp(after, <, 10);
)

/* =================================================================
 * Status bits: hit-target (bit 11) set on target, cleared on read.
 * ================================================================= */
CESTER_TEST(timerHitTargetFlagSetAndCleared, timer_tests,
    /* Warmup pass to prime icache */
    COUNTERS[2].target = 0x1000;
    COUNTERS[2].mode = TM_RESET_TARGET;
    BUSY_WAIT(50000);
    (void)COUNTERS[2].mode;
    (void)COUNTERS[2].mode;

    /* Real measurement */
    COUNTERS[2].mode = TM_RESET_TARGET;
    BUSY_WAIT(50000);

    uint16_t mode1 = COUNTERS[2].mode;
    uint16_t mode2 = COUNTERS[2].mode;

    int flag1 = (mode1 & TM_HIT_TARGET) ? 1 : 0;
    int flag2 = (mode2 & TM_HIT_TARGET) ? 1 : 0;
    /* First read: bit 11 should be set */
    cester_assert_int_eq(1, flag1);
    /* Second read: bit 11 should be cleared */
    cester_assert_int_eq(0, flag2);
)

/* =================================================================
 * Status bits: hit-overflow (bit 12) set on 0xFFFF, cleared on read.
 * ================================================================= */
CESTER_TEST(timerHitOverflowFlagSetAndCleared, timer_tests,
    COUNTERS[2].target = 0xFFFF;
    COUNTERS[2].mode = 0;  /* Free run */
    /* At sysclock ~33MHz, 0xFFFF counts = ~2ms */
    BUSY_WAIT(100000);

    uint16_t mode1 = COUNTERS[2].mode;
    uint16_t mode2 = COUNTERS[2].mode;

    /* First read: bit 12 should be set */
    cester_assert_cmp((int)(mode1 & TM_HIT_OVERFLOW), !=, 0);
    /* Second read: bit 12 should be cleared */
    cester_assert_int_eq(0, (int)(mode2 & TM_HIT_OVERFLOW));
)

/* =================================================================
 * IRQ request flag (bit 10): pulse mode vs toggle mode.
 * Pulse mode (bit7=0): bit 10 stays 1 after IRQ.
 * Toggle mode (bit7=1): bit 10 toggles, may read as 0.
 * ================================================================= */
CESTER_TEST(timerIrqPulseModeBit10, timer_tests,
    COUNTERS[2].target = 0x0080;
    COUNTERS[2].mode = TM_RESET_TARGET | TM_IRQ_TARGET | TM_IRQ_REPEAT;
    BUSY_WAIT(1000);

    uint16_t mode = COUNTERS[2].mode;
    /* Pulse mode: bit 10 should be 1 */
    cester_assert_cmp((int)(mode & TM_IRQ_REQUEST), !=, 0);
)

CESTER_TEST(timerIrqToggleModeBit10, timer_tests,
    /* In toggle mode, bit 10 alternates on each IRQ.
     * Read mode twice with different target counts between reads
     * to verify that bit 10 actually changes state. */
    COUNTERS[2].target = 0x0010;
    COUNTERS[2].mode = TM_RESET_TARGET | TM_IRQ_TARGET | TM_IRQ_REPEAT | TM_IRQ_TOGGLE;
    BUSY_WAIT(200);

    /* Sample bit 10 multiple times to detect toggling */
    int saw_zero = 0;
    int saw_one = 0;
    for (int i = 0; i < 50; i++) {
        /* Re-read mode (which clears status bits but bit 10 reflects toggle state) */
        uint16_t mode = COUNTERS[2].mode;
        if (mode & TM_IRQ_REQUEST) saw_one = 1;
        else saw_zero = 1;
        BUSY_WAIT(10);
    }

    /* In toggle mode, we should see both states */
    cester_assert_int_eq(1, saw_zero);
    cester_assert_int_eq(1, saw_one);
)

/* =================================================================
 * Timer 2 sync modes (bit 0):
 * Modes 0 and 3 = stop counter
 * Modes 1 and 2 = free run
 * ================================================================= */
CESTER_TEST(timerRc2SyncMode0Stop, timer_tests,
    COUNTERS[2].target = 0xFFFF;
    COUNTERS[2].mode = TM_SYNC_EN | TM_SYNC_MODE(0);
    BUSY_WAIT(50000);
    uint16_t v1 = COUNTERS[2].value;
    BUSY_WAIT(50000);
    uint16_t v2 = COUNTERS[2].value;

    cester_assert_int_eq(0, (int)(uint16_t)(v2 - v1));
)

CESTER_TEST(timerRc2SyncMode1Free, timer_tests,
    COUNTERS[2].target = 0xFFFF;
    COUNTERS[2].mode = TM_SYNC_EN | TM_SYNC_MODE(1);
    BUSY_WAIT(50000);
    uint16_t v1 = COUNTERS[2].value;
    BUSY_WAIT(50000);
    uint16_t v2 = COUNTERS[2].value;

    cester_assert_cmp((int)(uint16_t)(v2 - v1), >, 0);
)

CESTER_TEST(timerRc2SyncMode2Free, timer_tests,
    COUNTERS[2].target = 0xFFFF;
    COUNTERS[2].mode = TM_SYNC_EN | TM_SYNC_MODE(2);
    BUSY_WAIT(50000);
    uint16_t v1 = COUNTERS[2].value;
    BUSY_WAIT(50000);
    uint16_t v2 = COUNTERS[2].value;

    cester_assert_cmp((int)(uint16_t)(v2 - v1), >, 0);
)

CESTER_TEST(timerRc2SyncMode3Stop, timer_tests,
    COUNTERS[2].target = 0xFFFF;
    COUNTERS[2].mode = TM_SYNC_EN | TM_SYNC_MODE(3);
    BUSY_WAIT(50000);
    uint16_t v1 = COUNTERS[2].value;
    BUSY_WAIT(50000);
    uint16_t v2 = COUNTERS[2].value;

    cester_assert_int_eq(0, (int)(uint16_t)(v2 - v1));
)

/* =================================================================
 * Counter 0 gate modes (Hblank-synced).
 * ================================================================= */

/* Gate mode 0: pause during Hblank.
 * Counter should advance slower than free run. */
CESTER_TEST(timerC0GateMode0PauseDuringHblank, timer_tests,
    COUNTERS[0].target = 0xFFFF;

    /* Measure gated first, then free run, to avoid ordering bias */
    COUNTERS[0].mode = TM_SYNC_EN | TM_SYNC_MODE(0);
    BUSY_WAIT(20000);
    uint16_t gated = COUNTERS[0].value;

    COUNTERS[0].mode = 0;
    BUSY_WAIT(20000);
    uint16_t free_val = COUNTERS[0].value;

    /* Gated value should be less than free run (paused during Hblank) */
    cester_assert_cmp((int)gated, <, (int)free_val);
)

/* Gate mode 1: reset at Hblank.
 * Counter keeps resetting, should show small values. */
CESTER_TEST(timerC0GateMode1ResetAtHblank, timer_tests,
    COUNTERS[0].target = 0xFFFF;
    COUNTERS[0].mode = TM_SYNC_EN | TM_SYNC_MODE(1);
    BUSY_WAIT(50000);
    uint16_t val = COUNTERS[0].value;

    /* Value should be small - resets every scanline (~2130 sysclocks for NTSC) */
    cester_assert_cmp((int)val, <, 0x2000);
)

/* Gate mode 2: reset at Hblank + pause outside.
 * Counter only runs during Hblank and resets each time. */
CESTER_TEST(timerC0GateMode2ResetPauseOutside, timer_tests,
    COUNTERS[0].target = 0xFFFF;
    COUNTERS[0].mode = TM_SYNC_EN | TM_SYNC_MODE(2);
    BUSY_WAIT(50000);
    uint16_t val = COUNTERS[0].value;

    /* Should be small - only counts during Hblank period itself.
     * Hblank is ~200 sysclocks per scanline, so over many scanlines
     * this accumulates but stays much smaller than free run (~45000). */
    cester_assert_cmp((int)val, <, 0x2000);
)

/* Gate mode 3: pause until first Hblank, then free run.
 * After the initial pause, should count at full speed. */
CESTER_TEST(timerC0GateMode3FreeAfterHblank, timer_tests,
    COUNTERS[0].target = 0xFFFF;

    COUNTERS[0].mode = 0;
    BUSY_WAIT(50000);
    uint16_t free_val = COUNTERS[0].value;

    COUNTERS[0].mode = TM_SYNC_EN | TM_SYNC_MODE(3);
    BUSY_WAIT(50000);
    uint16_t gated = COUNTERS[0].value;

    /* After first Hblank, should be close to free run */
    int diff = (int)free_val - (int)gated;
    if (diff < 0) diff = -diff;
    cester_assert_cmp(diff, <, 0x2000);
)

/* =================================================================
 * PE2 scenario: Timer 2, sysclock/8, count to target, IRQ repeat.
 * This is the exact configuration that triggers the PE2 jitter hack
 * in the emulator (JITTER_FLAGS = Rc2OneEighthClock | RcIrqRegenerate | RcCountToTarget).
 * Verify counter value is proportional to elapsed time.
 * ================================================================= */
CESTER_TEST(timerPE2Scenario, timer_tests,
    /* Set up Timer 2 exactly as PE2 does */
    COUNTERS[2].target = 0x1000;
    COUNTERS[2].mode = TM_CLK_DIV8 | TM_IRQ_REPEAT | TM_RESET_TARGET | TM_IRQ_TARGET;

    /* Wait a known amount, then read */
    BUSY_WAIT(50000);
    uint16_t count = COUNTERS[2].value;

    /* Counter should be running and have a reasonable value.
     * At sysclock/8, 5000 loop iterations at ~4 cycles each = ~20000 cycles,
     * divided by 8 = ~2500 counts. Allow wide tolerance since loop timing
     * varies with compiler optimization and cache state. */
    cester_assert_cmp((int)count, >, 100);
    cester_assert_cmp((int)count, <, 0x1000);  /* Should not have wrapped past target */
)

/* =================================================================
 * Dotclock rate measurement.
 * Use Timer1 (hsync) to count 10 scanlines, read Timer0 (dotclock).
 * The ratio gives dots per scanline which depends on GPU hres.
 *
 * Hardware verified on SCPH-5501 NTSC in 512px mode:
 *   680 dots/scanline (expected 682 = 3413/5)
 * ================================================================= */
CESTER_TEST(timerDotclockRate, timer_tests,
    /* Timer1: hsync clock, free run */
    COUNTERS[1].target = 0xFFFF;
    COUNTERS[1].mode = TM_CLK_EXTERNAL;

    /* Timer0: dotclock, free run */
    COUNTERS[0].target = 0xFFFF;
    COUNTERS[0].mode = TM_CLK_EXTERNAL;

    /* Start on an hblank edge. A reset lands mid-line, so without this the
       first of the 10 counted lines is partial: in 256px mode that reads
       anywhere from 307 to 341 dots per line, depending on the phase. */
    COUNTERS[1].mode = TM_CLK_EXTERNAL;
    while (COUNTERS[1].value < 1) {}

    /* Reset both */
    COUNTERS[1].mode = TM_CLK_EXTERNAL;
    COUNTERS[0].mode = TM_CLK_EXTERNAL;

    /* Wait for 10 scanlines */
    while (COUNTERS[1].value < 10) {}

    int dots = COUNTERS[0].value;
    int lines = COUNTERS[1].value;
    int dots_per_line = dots / lines;
    ramsyscall_printf("OBS timerDotclockRate dots=%d lines=%d\n", dots, lines);

    /* Dots per scanline should be reasonable for any resolution:
     * Minimum: 256px mode = 341 dots/line (3413/10)
     * Maximum: 640px mode = 853 dots/line (3413/4)
     * Allow some tolerance for fractional rounding. */
    cester_assert_cmp(dots_per_line, >=, 330);
    cester_assert_cmp(dots_per_line, <=, 860);
)

/* =================================================================
 * Precise dotclock measurements per resolution.
 * Measures dots per N scanlines at each GPU horizontal resolution
 * in both NTSC and PAL modes. Uses 100 scanlines for precision.
 *
 * Hardware verified on SCPH-5501, 2026-04-08:
 *   256px: NTSC 341, PAL 340
 *   320px: NTSC 426, PAL 426 (rounds UP from 425.75)
 *   512px: NTSC 682, PAL 681
 *   640px: NTSC 853, PAL 851
 *   368px: NTSC 487, PAL 486
 * ================================================================= */

CESTER_BODY(
static int measureDotsPerLine(int scanlines) {
    /* Timer1: hsync clock, free run */
    COUNTERS[1].target = 0xFFFF;
    COUNTERS[1].mode = TM_CLK_EXTERNAL;

    /* Timer0: dotclock, free run */
    COUNTERS[0].target = 0xFFFF;
    COUNTERS[0].mode = TM_CLK_EXTERNAL;

    /* Reset both by re-writing mode */
    COUNTERS[1].mode = TM_CLK_EXTERNAL;
    COUNTERS[0].mode = TM_CLK_EXTERNAL;

    /* Wait for exactly N scanlines */
    while (COUNTERS[1].value < scanlines) {}

    int dots = COUNTERS[0].value;
    int lines = COUNTERS[1].value;
    return (dots + lines / 2) / lines;
}
)

/* 256px NTSC: 3413/10 = 341.3 -> 341 */
CESTER_TEST(timerDotclock256NTSC, timer_tests,
    struct DisplayModeConfig cfg = { HR_256, VR_240, VM_NTSC, CD_15BITS, VI_OFF, HRE_NORMAL };
    setDisplayMode(&cfg);
    waitVSync();
    waitVSync();
    measureDotsPerLine(50);
    int dpl = measureDotsPerLine(50);
    cester_assert_cmp(dpl, >=, 341 - 1); cester_assert_cmp(dpl, <=, 341 + 1);
)

/* 256px PAL: 3406/10 = 340.6 -> 340 */
CESTER_TEST(timerDotclock256PAL, timer_tests,
    struct DisplayModeConfig cfg = { HR_256, VR_240, VM_PAL, CD_15BITS, VI_OFF, HRE_NORMAL };
    setDisplayMode(&cfg);
    waitVSync();
    waitVSync();
    measureDotsPerLine(50);
    int dpl = measureDotsPerLine(50);
    cester_assert_cmp(dpl, >=, 340 - 1); cester_assert_cmp(dpl, <=, 340 + 1);
)

/* 320px NTSC: 3413/8 = 426.625 -> 426 */
CESTER_TEST(timerDotclock320NTSC, timer_tests,
    struct DisplayModeConfig cfg = { HR_320, VR_240, VM_NTSC, CD_15BITS, VI_OFF, HRE_NORMAL };
    setDisplayMode(&cfg);
    waitVSync();
    waitVSync();
    measureDotsPerLine(50);
    int dpl = measureDotsPerLine(50);
    cester_assert_cmp(dpl, >=, 426 - 1); cester_assert_cmp(dpl, <=, 426 + 1);
)

/* 320px PAL: 3406/8 = 425.75 -> 426 (only mode that rounds up) */
CESTER_TEST(timerDotclock320PAL, timer_tests,
    struct DisplayModeConfig cfg = { HR_320, VR_240, VM_PAL, CD_15BITS, VI_OFF, HRE_NORMAL };
    setDisplayMode(&cfg);
    waitVSync();
    waitVSync();
    measureDotsPerLine(50);
    int dpl = measureDotsPerLine(50);
    cester_assert_cmp(dpl, >=, 426 - 1); cester_assert_cmp(dpl, <=, 426 + 1);
)

/* 512px NTSC: 3413/5 = 682.6 -> 682 */
CESTER_TEST(timerDotclock512NTSC, timer_tests,
    struct DisplayModeConfig cfg = { HR_512, VR_240, VM_NTSC, CD_15BITS, VI_OFF, HRE_NORMAL };
    setDisplayMode(&cfg);
    waitVSync();
    waitVSync();
    measureDotsPerLine(50);
    int dpl = measureDotsPerLine(50);
    cester_assert_cmp(dpl, >=, 682 - 1); cester_assert_cmp(dpl, <=, 682 + 1);
)

/* 512px PAL: 3406/5 = 681.2 -> 681 */
CESTER_TEST(timerDotclock512PAL, timer_tests,
    struct DisplayModeConfig cfg = { HR_512, VR_240, VM_PAL, CD_15BITS, VI_OFF, HRE_NORMAL };
    setDisplayMode(&cfg);
    waitVSync();
    waitVSync();
    measureDotsPerLine(50);
    int dpl = measureDotsPerLine(50);
    cester_assert_cmp(dpl, >=, 681 - 1); cester_assert_cmp(dpl, <=, 681 + 1);
)

/* 640px NTSC: 3413/4 = 853.25 -> 853 */
CESTER_TEST(timerDotclock640NTSC, timer_tests,
    struct DisplayModeConfig cfg = { HR_640, VR_240, VM_NTSC, CD_15BITS, VI_OFF, HRE_NORMAL };
    setDisplayMode(&cfg);
    waitVSync();
    waitVSync();
    measureDotsPerLine(50);
    int dpl = measureDotsPerLine(50);
    cester_assert_cmp(dpl, >=, 853 - 1); cester_assert_cmp(dpl, <=, 853 + 1);
)

/* 640px PAL: 3406/4 = 851.5 -> 851 */
CESTER_TEST(timerDotclock640PAL, timer_tests,
    struct DisplayModeConfig cfg = { HR_640, VR_240, VM_PAL, CD_15BITS, VI_OFF, HRE_NORMAL };
    setDisplayMode(&cfg);
    waitVSync();
    waitVSync();
    measureDotsPerLine(50);
    int dpl = measureDotsPerLine(50);
    cester_assert_cmp(dpl, >=, 851 - 1); cester_assert_cmp(dpl, <=, 851 + 1);
)

/* 368px NTSC: 3413/7 = 487.57 -> 487 */
CESTER_TEST(timerDotclock368NTSC, timer_tests,
    struct DisplayModeConfig cfg = { HR_256, VR_240, VM_NTSC, CD_15BITS, VI_OFF, HRE_368 };
    setDisplayMode(&cfg);
    waitVSync();
    waitVSync();
    measureDotsPerLine(50);
    int dpl = measureDotsPerLine(50);
    cester_assert_cmp(dpl, >=, 487 - 1); cester_assert_cmp(dpl, <=, 487 + 1);
)

/* 368px PAL: 3406/7 = 486.57 -> 486 */
CESTER_TEST(timerDotclock368PAL, timer_tests,
    struct DisplayModeConfig cfg = { HR_256, VR_240, VM_PAL, CD_15BITS, VI_OFF, HRE_368 };
    setDisplayMode(&cfg);
    waitVSync();
    waitVSync();
    measureDotsPerLine(50);
    int dpl = measureDotsPerLine(50);
    cester_assert_cmp(dpl, >=, 486 - 1); cester_assert_cmp(dpl, <=, 486 + 1);
)

/* =================================================================
 * Reset period, measured by accumulation. Timer 2 runs reset-on-target
 * for N periods while timer 0 counts the system clock as the reference;
 * the per-period dwell after reaching target shows up as the slope of
 * elapsed cycles against target. Measured on SCPH-5501 and SCPH-7001: the
 * period is target+2 cycles on the system clock and exactly target*8 on
 * System Clock/8. The run edges cost a few cycles, hence the tolerance.
 * ================================================================= */

CESTER_BODY(
static uint32_t timePeriods(uint16_t mode, uint16_t target, uint32_t periods) {
    COUNTERS[0].mode = 0;
    COUNTERS[2].target = target;
    COUNTERS[2].mode = mode;
    uint16_t last2 = COUNTERS[2].value;
    /* Align to a wrap of timer 2 first. */
    for (;;) {
        uint16_t v = COUNTERS[2].value;
        if (v < last2) break;
        last2 = v;
    }
    uint16_t last0 = COUNTERS[0].value;
    uint32_t elapsed = 0;
    last2 = COUNTERS[2].value;
    uint32_t wraps = 0;
    while (wraps < periods) {
        uint16_t v2 = COUNTERS[2].value;
        uint16_t v0 = COUNTERS[0].value;
        elapsed += (uint16_t)(v0 - last0);
        last0 = v0;
        if (v2 < last2) wraps++;
        last2 = v2;
    }
    return elapsed;
}

static uint32_t reportPeriod(const char *name, uint16_t mode, uint16_t target, uint32_t periods) {
    uint32_t e = timePeriods(mode, target, periods);
    uint32_t perx100 = (e * 100u) / periods;
    ramsyscall_printf("PERIOD %-6s target=%5u N=%5u elapsed=%8u per=%u.%02u cpu cycles\n",
                      name, target, periods, e, perx100 / 100u, perx100 % 100u);
    return e;
}

/*
 * The elapsed count can carry a one-time offset: pcsx-redux reads 19 to 133 cycles over 10000
 * periods while every per-period figure is exact to 0.01, and silicon reads within 9. The
 * allowance is a fixed 160 cycles, so any per-period drift above 0.016 cycle still fails.
 */
static int periodIs(uint32_t elapsed, uint32_t period, uint32_t periods) {
    uint32_t want = period * periods;
    return elapsed + 160 >= want && elapsed <= want + 160;
}
)

CESTER_TEST(reset_period_accumulated, timer_tests,
    uint32_t s200 = reportPeriod("sys", TM_RESET_TARGET, 200, 10000);
    uint32_t s400 = reportPeriod("sys", TM_RESET_TARGET, 400, 10000);
    uint32_t d50 = reportPeriod("div8", TM_RESET_TARGET | TM_CLK_DIV8, 50, 10000);
    uint32_t d100 = reportPeriod("div8", TM_RESET_TARGET | TM_CLK_DIV8, 100, 10000);
    uint32_t f = reportPeriod("free", 0, 0, 100);
    uint32_t f8 = reportPeriod("free8", TM_CLK_DIV8, 0, 20);
    COUNTERS[2].mode = 0;
    cester_assert_true(periodIs(s200, 202, 10000));
    cester_assert_true(periodIs(s400, 402, 10000));
    cester_assert_true(periodIs(d50, 400, 10000));
    cester_assert_true(periodIs(d100, 800, 10000));
    cester_assert_true(periodIs(f, 65536, 100));
    cester_assert_true(periodIs(f8, 524288, 20));
)

/* =================================================================
 * NTSC frame and scanline length in CPU cycles, over 60 fields.
 * A line is 3412.5 video cycles at 53.693175 MHz: 2152.55 CPU cycles,
 * 566120.8 per 263-line field. Silicon reads 2152.51-2152.55 per line
 * on SCPH-1000, 1001 and 5501, and 566121.6 per field on a DTL-H2700.
 * Timer 2 runs on the system clock and is unwrapped by polling; vblank
 * is the I_STAT bit 0 edge. Timer 1 counts hblanks across the window.
 * ================================================================= */
CESTER_BODY(
static uint16_t readHblankStable(void) {
    uint16_t a = COUNTERS[1].value, b;
    while ((b = COUNTERS[1].value) != a) a = b;
    return a;
}
)

CESTER_TEST(timerNTSCFrameLength, timer_tests,
    GPU_STATUS = 0x08000001; /* NTSC, 320 wide, 240 lines */
    GPU_STATUS = 0x03000000; /* display on */
    COUNTERS[1].target = 0xFFFF;
    COUNTERS[1].mode = TM_CLK_EXTERNAL;
    COUNTERS[2].target = 0xFFFF;
    COUNTERS[2].mode = 0;
    BUSY_WAIT(200000);

    IREG = ~1u;
    while (!(IREG & 1)) {}
    IREG = ~1u;
    uint16_t lastC = COUNTERS[2].value;
    uint16_t l0 = readHblankStable();
    uint32_t cycles = 0, fields = 0;
    while (fields < 60) {
        uint16_t c = COUNTERS[2].value;
        cycles += (uint16_t)(c - lastC);
        lastC = c;
        if (IREG & 1) {
            IREG = ~1u;
            fields++;
        }
    }
    uint32_t lines = (uint16_t)(readHblankStable() - l0);
    uint32_t perField = cycles / fields;
    uint32_t perLineX100 = (cycles / lines) * 100 + ((cycles % lines) * 100) / lines;
    ramsyscall_printf("OBS timerNTSCFrameLength cycles=%d fields=%d lines=%d perField=%d perLine=%d.%02d\n",
                      (int)cycles, (int)fields, (int)lines, (int)perField, (int)(perLineX100 / 100),
                      (int)(perLineX100 % 100));
    /* 100 ppm either side of 566121 cycles, 60 * 263 hblanks. */
    cester_assert_cmp(perField, >=, 566064);
    cester_assert_cmp(perField, <=, 566178);
    cester_assert_cmp(lines, >=, 15779);
    cester_assert_cmp(lines, <=, 15781);
)

/* =================================================================
 * Timer 1 on hblanks, with an interrupt at a target it does not reset
 * at, and the target moved 7 lines on at every interrupt. Reaching a
 * target must not cost the counter a tick: it still counts one per
 * line, and the interrupts come every 7 lines.
 * ================================================================= */
CESTER_MAYBE_TEST(timerHblankMovingTarget, timer_tests,
    GPU_STATUS = 0x08000001; /* NTSC, 320 wide, 240 lines */
    GPU_STATUS = 0x03000000; /* display on */
    COUNTERS[1].target = 0xFFFF;
    COUNTERS[1].mode = TM_CLK_EXTERNAL;
    BUSY_WAIT(200000);

    IREG = ~1u;
    while (!(IREG & 1)) {}
    IREG = ~0x21u;
    COUNTERS[1].mode = TM_CLK_EXTERNAL | TM_IRQ_TARGET | TM_IRQ_REPEAT;
    COUNTERS[1].target = 7;
    IREG = ~0x20u;
    uint32_t target = 7;
    uint32_t fields = 0;
    uint32_t irqs = 0;
    uint32_t offTarget = 0;
    int offBy = 0;
    while (fields < 60) {
        uint32_t ireg = IREG;
        if (ireg & 0x20) {
            uint16_t seen = readHblankStable();
            if (seen != target) {
                offTarget++;
                offBy = (int16_t)(seen - target);
            }
            target += 7;
            COUNTERS[1].target = target;
            IREG = ~0x20u;
            irqs++;
        }
        if (ireg & 1) {
            IREG = ~1u;
            fields++;
        }
    }
    uint32_t lines = readHblankStable();
    COUNTERS[1].mode = 0;
    ramsyscall_printf("OBS timerHblankMovingTarget fields=%d lines=%d irqs=%d offTarget=%d offBy=%d\n",
                      (int)fields, (int)lines, (int)irqs, (int)offTarget, offBy);
    /* 60 * 263 hblanks, an interrupt every 7. */
    cester_assert_cmp(lines, >=, 15779);
    cester_assert_cmp(lines, <=, 15781);
    cester_assert_uint_eq(lines / 7, irqs);
    /* Silicon reads another count at 0 to 3 of the 2254 interrupts. */
    cester_assert_cmp(offTarget, <=, 16);
)

/* =================================================================
 * Writing a target leaves the counter's prescaler alone: timer 2 on
 * the system clock / 8 keeps step with timer 0 on the system clock
 * through 4000 target writes.
 * ================================================================= */
CESTER_BODY(
static int32_t targetWriteDrift(int writes) {
    uint32_t cycles = 0;
    uint32_t ticks = 0;
    COUNTERS[0].target = 0xFFFF;
    COUNTERS[0].mode = 0;
    COUNTERS[2].target = 0xFFFF;
    COUNTERS[2].mode = TM_CLK_DIV8;
    uint16_t last0 = COUNTERS[0].value;
    uint16_t last2 = COUNTERS[2].value;
    for (int i = 0; i < 4000; i++) {
        if (writes) COUNTERS[2].target = 0xF000 | (i & 0xff);
        uint16_t v0 = COUNTERS[0].value;
        uint16_t v2 = COUNTERS[2].value;
        cycles += (uint16_t)(v0 - last0);
        ticks += (uint16_t)(v2 - last2);
        last0 = v0;
        last2 = v2;
    }
    COUNTERS[2].mode = 0;
    return (int32_t)(cycles - ticks * 8);
}
)

CESTER_MAYBE_TEST(timerTargetWriteKeepsPhase, timer_tests,
    int32_t without = targetWriteDrift(0);
    int32_t with = targetWriteDrift(1);
    ramsyscall_printf("OBS timerTargetWriteKeepsPhase drift without=%d with=%d\n", (int)without, (int)with);
    cester_assert_cmp(without, >=, -16);
    cester_assert_cmp(without, <=, 16);
    cester_assert_cmp(with, >=, -16);
    cester_assert_cmp(with, <=, 16);
)

/* A target moved below a running count is not a hit: the counter goes on from where it is. */
CESTER_MAYBE_TEST(timerTargetMovedBelowCount, timer_tests,
    COUNTERS[2].target = 0xF000;
    COUNTERS[2].mode = TM_RESET_TARGET | TM_CLK_DIV8;
    while (COUNTERS[2].value < 2000) {}
    uint16_t mode0 = COUNTERS[2].mode;
    uint16_t before = COUNTERS[2].value;
    COUNTERS[2].target = 1500;
    uint16_t after = COUNTERS[2].value;
    BUSY_WAIT(2000);
    uint16_t later = COUNTERS[2].value;
    uint16_t mode = COUNTERS[2].mode;
    COUNTERS[2].mode = 0;
    ramsyscall_printf("OBS timerTargetMovedBelowCount before=%d after=%d later=%d mode0=%04x mode=%04x\n",
                      (int)before, (int)after, (int)later, (int)mode0, (int)mode);
    cester_assert_cmp(after, >=, before);
    cester_assert_cmp(after, <=, before + 50);
    cester_assert_cmp(later, >, after);
    cester_assert_int_eq(0, (int)(mode & TM_HIT_TARGET));
)
