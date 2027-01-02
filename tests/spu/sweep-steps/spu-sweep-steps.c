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
// Volume sweeps and the ADSR envelope, step by step: the levels they go through, read from the current volume
// registers and from ENVX. When a step comes is in the other tests.
// A linear decrease may go past zero and is heard there for one sample, whatever the rate is. An exponential
// increase is slower above 6000h and below -6000h.

#include <stdint.h>

#include "common/hardware/counters.h"
#include "common/hardware/dma.h"
#include "common/hardware/spu.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"
#include "tests/spu/spu-dma-write.h"

#define SAMPLE 0x20000u
#define ENVX1 0x1f801c1cu
// Root counter 2 at an eighth of the system clock.
#define TICKS 96u
#define LEVELS 14

// clang-format off

CESTER_BODY(
static uint32_t s_data[16];
static const int16_t c_from[8] = {0, 0x2222, 0x5ffe, 0x7ffe, -0x2222, -0x8000, 0x0010, -0x0010};
static int16_t s_seen[LEVELS];
static uint16_t s_when[LEVELS];

static volatile uint16_t *half(uint32_t address) { return (volatile uint16_t *)address; }
static uint16_t now(void) { return (uint16_t)COUNTERS[2].value; }
static void until(uint16_t origin, unsigned ticks) { while ((uint16_t)(now() - origin) < ticks); }

static void setup(void) {
    COUNTERS[2].mode = 0x0200;
    DPCR |= 0x000b0000;
    SPU_CTRL = 0xc000;
    SPU_VOL_MAIN_LEFT = 0;
    SPU_VOL_MAIN_RIGHT = 0;
    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xffff;
    until(now(), 50000);
}

static int expected(int exponential, int decrease, int negative, unsigned rate, int level) {
    if (decrease && !negative && level <= 0) return 0;
    if (decrease && negative && !exponential && level >= 0) return 0;
    int shift = rate >> 2;
    if (exponential && !decrease && (level >= 0x6000 || level < -0x6000)) shift += 2;
    int step = (decrease != negative || (exponential && decrease)) ? -8 + (int)(rate & 3) : 7 - (int)(rate & 3);
    if (shift < 11) step *= 1 << (11 - shift);
    if (exponential && decrease) step = (step * level) >> 15;
    level += step;
    return level > 0x7fff ? 0x7fff : level < -0x8000 ? -0x8000 : level;
}

// Starts it with the write, and collects the levels until nothing has moved for 16 steps, or four of an
// exponential increase above 6000h. At the rates with a step in every sample it is 7 samples or more.
static int follow(uint32_t level, uint32_t address, uint16_t value, unsigned rate) {
    const unsigned shift = rate >> 2;
    const unsigned quiet = 4 * (shift > 9 ? TICKS << (shift - 9) : TICKS) + 300;
    volatile uint16_t *current = half(level);
    int count = 0;
    uint16_t last = *current;
    s_seen[count++] = last;
    *half(address) = value;
    uint16_t since = now();
    s_when[0] = since;
    while (count < LEVELS) {
        const uint16_t level = *current;
        if (level != last) {
            since = now();
            last = level;
            s_when[count] = since;
            s_seen[count++] = level;
        } else if ((uint16_t)(now() - since) > quiet) {
            break;
        }
    }
    return count;
}

// 0 when the levels are the expected ones, and one past zero lasted a sample.
static int wrong(int count, int exponential, int decrease, int negative, unsigned rate) {
    for (int i = 0; i < count; i++) {
        const int next = expected(exponential, decrease, negative, rate, s_seen[i]);
        if (i == count - 1) return count < LEVELS && next != s_seen[i];
        if (s_seen[i + 1] != next) return 1;
        if (decrease && !next && !(negative && exponential) && (s_seen[i] < 0) != negative) {
            // Past zero for one sample, and a start there ends as soon as the write is noticed.
            const uint16_t lasted = s_when[i + 1] - s_when[i];
            if ((i && lasted < TICKS - 24) || lasted > (i ? TICKS + 24 : 3 * TICKS)) return 1;
        }
    }
    return 0;
}

static void show(const char *what, unsigned value, int count) {
    ramsyscall_printf("OBS spu-sweep-steps %s %x:", what, value);
    for (int i = 0; i < count; i++) ramsyscall_printf(" %d", s_seen[i]);
    ramsyscall_printf("\n");
}
)

CESTER_BEFORE_ALL(spu_sweep_steps,
    // An interrupt handler would hold up what is timed here.
    IMASK = 0;
)

CESTER_TEST(volume_sweeps, spu_sweep_steps,
    // Voice 1 left and right, voice 22 left, main left and right, each with its current volume.
    static const uint32_t c_register[5] = {0x1f801c10, 0x1f801c12, 0x1f801d60, 0x1f801d80, 0x1f801d82};
    static const uint32_t c_current[5] = {0x1f801e04, 0x1f801e06, 0x1f801e58, 0x1f801db8, 0x1f801dba};
    setup();
    int bad = 0;
    unsigned arm = 0;
    for (unsigned mode = 0; mode < 8; mode++) {
        for (unsigned rate = 0; rate < 17 * 4; rate++) {
            for (int from = 0; from < 8; from++) {
                const int side = arm++ % 5;
                *half(c_register[side]) = ((uint16_t)c_from[from] >> 1) & 0x7fff;
                until(now(), 300);
                const uint16_t sweep = 0x8000 | mode << 12 | rate;
                const int count = follow(c_current[side], c_register[side], sweep, rate);
                if (s_seen[0] != c_from[from] || wrong(count, mode >> 2, (mode >> 1) & 1, mode & 1, rate)) {
                    if (bad++ < 8) show("sweep", sweep, count);
                }
            }
        }
    }
    ramsyscall_printf("OBS spu-sweep-steps sweeps wrong: %d of %d\n", bad, arm);
    cester_assert_int_eq(0, bad);
)

CESTER_TEST(envelopes, spu_sweep_steps,
    setup();
    for (int i = 0; i < 16; i++) s_data[i] = (i & 3) ? 0 : 0x0700;
    spu_dma_write(SAMPLE, s_data, sizeof(s_data));
    int bad = 0;
    int arms = 0;
    // Sustain up and down, linear and exponential, then release.
    for (int kind = 0; kind < 6; kind++) {
        const int exponential = kind < 4 ? kind >> 1 : kind & 1;
        const int decrease = kind < 4 ? kind & 1 : 1;
        for (unsigned rate = 0; rate < 17 * 4; rate += kind < 4 ? 1 : 4) {
            for (int from = 0; from < 8; from++) {
                // Sustain level 15 and a frozen sustain, so that ENVX can be written and holds.
                SPU_VOICES[1].volumeLeft = 0;
                SPU_VOICES[1].volumeRight = 0;
                SPU_VOICES[1].adsrLo = 0x000f;
                SPU_VOICES[1].adsrHi = 0x1fc0;
                SPU_VOICES[1].sampleRate = 0x1000;
                SPU_VOICES[1].sampleStartAddr = SAMPLE >> 3;
                SPU_KEY_ON_LOW = 2;
                until(now(), TICKS * 24);
                *half(ENVX1) = c_from[from];
                until(now(), 40);
                *half(ENVX1) = c_from[from];
                until(now(), 300);
                int count;
                if (kind < 4) {
                    count = follow(ENVX1, 0x1f801c1a, exponential << 15 | decrease << 14 | rate << 6, rate);
                } else {
                    SPU_VOICES[1].adsrHi = 0x1fc0 | exponential << 5 | rate >> 2;
                    count = follow(ENVX1, 0x1f801d8c, 2, rate);
                }
                arms++;
                if (s_seen[0] != c_from[from] || wrong(count, exponential, decrease, 0, rate)) {
                    if (bad++ < 8) show(kind < 4 ? "sustain" : "release", kind << 12 | rate, count);
                }
                SPU_VOICES[1].adsrHi = 0;
                SPU_KEY_OFF_LOW = 2;
                until(now(), TICKS * 12);
            }
        }
    }
    ramsyscall_printf("OBS spu-sweep-steps envelopes wrong: %d of %d\n", bad, arms);
    cester_assert_int_eq(0, bad);
)

// The sustain level is compared with bits 11 to 14 of the level on every sample, but 7FFFh is never at it. The decay
// is the slowest there is, a step every 16 samples, and the sustain rises by 7 every fourth.
CESTER_TEST(from_decay_to_sustain, spu_sweep_steps,
    static const struct {
        int16_t sustain;
        int16_t from;
        int16_t then[2];
    } c_arms[] = {
        {15, 0x7800, {0x7807, 0x780e}}, {15, 0x7fff, {0x7ff7, 0x7ffe}}, {15, -1, {0x0006, 0x000d}},
        {14, 0x7800, {0x77f8, 0x77ff}}, {14, 0x77ff, {0x7806, 0x780d}}, {14, -0x0801, {-0x07fa, -0x07f3}},
        {14, -0x0800, {0, 7}}, {5, 0x3000, {0x2ffd, 0x3004}}, {5, 0x2fff, {0x3006, 0x300d}},
        {5, -0x5001, {-0x4ffa, -0x4ff3}}, {5, -0x5000, {0, 7}}, {0, 0x0800, {0x07ff, 0x0806}}, {0, -0x2222, {0, 7}},
        {0, -0x8000, {-0x7ff9, -0x7ff2}}};
    setup();
    for (int i = 0; i < 16; i++) s_data[i] = (i & 3) ? 0 : 0x0700;
    spu_dma_write(SAMPLE, s_data, sizeof(s_data));
    int bad = 0;
    int lost = 0;
    for (int again = 0; again < 4; again++) {
        for (unsigned i = 0; i < sizeof(c_arms) / sizeof(c_arms[0]); i++) {
            SPU_VOICES[1].volumeLeft = 0;
            SPU_VOICES[1].volumeRight = 0;
            SPU_VOICES[1].adsrLo = 0x00f0;
            SPU_VOICES[1].adsrHi = 0x34 << 6;
            SPU_VOICES[1].sampleRate = 0x1000;
            SPU_VOICES[1].sampleStartAddr = SAMPLE >> 3;
            SPU_KEY_ON_LOW = 2;
            for (int j = 0; j < 100000 && *half(ENVX1) != 0x7fff; j++);
            until(now(), TICKS * 2 + again * 37 + lost * 29);
            SPU_VOICES[1].adsrLo = 0x00f0 | c_arms[i].sustain;
            // The voice may be in its sustain by then at level 15, which 7FFFh keeps it from.
            const int count = follow(ENVX1, ENVX1, c_arms[i].from, 14 * 4);
            // The level before the write, unless that is the same, and the one written.
            const int first = s_seen[0] == c_arms[i].from ? 1 : 2;
            // A write just as the SPU updates the level is lost, or seen too late: once more, a little later.
            if (count < first + 2 || s_seen[first - 1] != c_arms[i].from) {
                if (lost++ < 20) i--;
            } else if (s_seen[first] != c_arms[i].then[0] || s_seen[first + 1] != c_arms[i].then[1]) {
                if (bad++ < 8) show("decay", c_arms[i].sustain, count > 6 ? 6 : count);
            }
            SPU_VOICES[1].adsrHi = 0;
            until(now(), TICKS * 2);
            SPU_KEY_OFF_LOW = 2;
            until(now(), TICKS * 12);
        }
    }
    ramsyscall_printf("OBS spu-sweep-steps decays wrong: %d, writes lost: %d\n", bad, lost);
    cester_assert_int_le(lost, 20);
    cester_assert_int_eq(0, bad);
)
