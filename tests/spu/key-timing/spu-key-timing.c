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

// When the SPU takes key-ons and key-offs, and how the slowest exponential rises step.
//
// KON and KOFF are looked at every two samples, and a second write to the same register before that
// replaces the first. For the length of one such look after its own key-on, a voice does not see
// key-ons or key-offs, so a key-off right after the key-on is lost.
//
// The start address is not taken at the write either: one written up to 1.5 samples after the look
// still counts, so for this note a write within a sample of the key-on always does, and one 4
// samples after it never. ENVX stays 0 until the attack starts, whatever is written to it.
//
// An exponential increase steps a quarter as often from 6000h on, with the shift larger by 2. At
// shifts 30 and 31 that overflows: they step every 32 and 64 samples there, far faster than below.

#include <stdint.h>

#include "common/hardware/dma.h"
#include "common/hardware/hwregs.h"
#include "common/hardware/spu.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"
#include "tests/spu/spu-dma-write.h"
#include "tests/spu/spu-test-util.h"

#define SAMPLE 0x2000u
#define ONE_SHOT 0x2020u
#define RUNS 32

// clang-format off

CESTER_BODY(
// spu_dma_write() takes 64 bytes at a time.
static uint16_t s_block[32] __attribute__((aligned(4)));

// Timer 2 at an 8th of the CPU clock: 96 for a sample.
static void samples(unsigned count) {
    while (count--) {
        const uint16_t start = CLOCK;
        while ((uint16_t)(CLOCK - start) < 96);
    }
}

// Releases all voices down to 0 and gets voices 1 to 17 ready for a note. Their attack adds 7 every sample, and once a release has
// started with this setting the level stays where it is.
static void quiet(void) {
    for (int voice = 1; voice < 18; voice++) SPU_VOICES[voice].adsrHi = 0;
    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xff;
    samples(20);
    for (int voice = 1; voice < 18; voice++) SPU_VOICES[voice].adsrHi = 0x1fdf;
}

static int rises(int voice) {
    const uint16_t before = ENVX(voice);
    samples(8);
    return ENVX(voice) != before;
}
)

CESTER_BEFORE_ALL(spu_key_timing,
    // An interrupt handler would hold up what is timed here.
    IMASK = 0;
    DPCR |= 0x000b0000;
    *(volatile uint32_t *)0x1f801124 = 0x0200;
    SPU_CTRL = 0xc000;
    SPU_VOL_MAIN_LEFT = 0;
    SPU_VOL_MAIN_RIGHT = 0;
    SPU_PITCH_MOD_LOW = 0;
    SPU_PITCH_MOD_HIGH = 0;
    SPU_NOISE_EN_LOW = 0;
    SPU_NOISE_EN_HIGH = 0;
    SPU_RAM_DTC = 4;
    for (int i = 0; i < 32; i++) s_block[i] = (i & 7) ? 0x4444 : 0x0700;
    spu_dma_write(SAMPLE, s_block, sizeof(s_block));
    for (int voice = 0; voice < 24; voice++) {
        SPU_VOICES[voice].volumeLeft = 0;
        SPU_VOICES[voice].volumeRight = 0;
        SPU_VOICES[voice].sampleRate = 0x1000;
        SPU_VOICES[voice].sampleStartAddr = SAMPLE >> 3;
        SPU_VOICES[voice].adsrLo = 0x2cff;
        SPU_VOICES[voice].adsrHi = 0;
    }
)

// The two writes are a few cycles apart. Once in a while the SPU looks right between them.
CESTER_TEST(a_second_write_replaces_the_first, spu_key_timing,
    int first = 0;
    int second = 0;
    int cancelled = 0;
    int released = 0;
    for (int n = 0; n < RUNS; n++) {
        quiet();
        SPU_KEY_ON_LOW = 2;
        SPU_KEY_ON_LOW = 4;
        samples(20 + (n & 3));
        first += rises(1);
        second += rises(2);
        quiet();
        SPU_KEY_ON_LOW = 2;
        SPU_KEY_ON_LOW = 0;
        samples(20);
        cancelled += rises(1);
        quiet();
        SPU_KEY_ON_LOW = 2;
        samples(20);
        SPU_KEY_OFF_LOW = 2;
        SPU_KEY_OFF_LOW = 0;
        samples(4);
        released += !rises(1);
    }
    ramsyscall_printf("OBS spu-key-timing replaced: first %d, second %d, cancelled %d, released %d of %d\n", first, second,
                      cancelled, released, RUNS);
    cester_assert_int_le(first, RUNS / 4);
    cester_assert_int_eq(RUNS, second);
    cester_assert_int_le(cancelled, RUNS / 4);
    cester_assert_int_le(released, RUNS / 4);
)

CESTER_TEST(writes_apart_or_to_the_other_half_all_count, spu_key_timing,
    int halves = 0;
    int apart = 0;
    for (int n = 0; n < RUNS; n++) {
        quiet();
        SPU_KEY_ON_LOW = 2;
        SPU_KEY_ON_HIGH = 2;
        samples(20 + (n & 3));
        halves += rises(1) + rises(17);
        quiet();
        SPU_KEY_ON_LOW = 2;
        samples(3);
        SPU_KEY_ON_LOW = 4;
        samples(20);
        apart += rises(1) + rises(2);
    }
    cester_assert_int_eq(2 * RUNS, halves);
    cester_assert_int_eq(2 * RUNS, apart);
)

CESTER_TEST(a_key_off_right_after_the_key_on_is_lost, spu_key_timing,
    int atOnce = 0;
    int later = 0;
    int before = 0;
    int even = 0;
    for (int n = 0; n < RUNS; n++) {
        quiet();
        SPU_KEY_ON_LOW = 2;
        SPU_KEY_OFF_LOW = 2;
        samples(20 + (n & 3));
        atOnce += rises(1);
        quiet();
        SPU_KEY_OFF_LOW = 2;
        SPU_KEY_ON_LOW = 2;
        samples(20);
        before += rises(1);
        quiet();
        SPU_KEY_ON_LOW = 2;
        samples(8 + (n & 7));
        SPU_KEY_OFF_LOW = 2;
        samples(8);
        later += rises(1);
        // Both land on the same two sample grid.
        even += !(ENVX(1) / 7 & 1);
    }
    ramsyscall_printf("OBS spu-key-timing key-off: at once %d, before %d, later %d, even %d\n", atOnce, before, later, even);
    cester_assert_int_eq(RUNS, atOnce);
    cester_assert_int_eq(RUNS, before);
    cester_assert_int_eq(0, later);
    cester_assert_int_eq(0, even);
)

CESTER_TEST(the_start_address_is_taken_after_the_key_on, spu_key_timing,
    static const uint8_t delays[4] = {0, 1, 4, 5};
    int loops[4] = {0, 0, 0, 0};
    for (int i = 0; i < 32; i++) s_block[i] = i ? 0 : 0x0100;
    spu_dma_write(ONE_SHOT, s_block, sizeof(s_block));
    for (int n = 0; n < RUNS; n++) {
        const int i = n & 3;
        quiet();
        SPU_VOICES[1].sampleStartAddr = ONE_SHOT >> 3;
        samples(8 + (n >> 2 & 1));
        SPU_KEY_ON_LOW = 2;
        samples(delays[i]);
        SPU_VOICES[1].sampleStartAddr = SAMPLE >> 3;
        samples(60);
        loops[i] += ENVX(1) != 0;
    }
    ramsyscall_printf("OBS spu-key-timing start address after 0, 1, 4, 5 samples: %d, %d, %d, %d of %d\n", loops[0],
                      loops[1], loops[2], loops[3], RUNS / 4);
    cester_assert_int_eq(RUNS / 4, loops[0]);
    cester_assert_int_eq(RUNS / 4, loops[1]);
    cester_assert_int_eq(0, loops[2]);
    cester_assert_int_eq(0, loops[3]);
)

CESTER_TEST(the_level_stays_zero_until_the_attack, spu_key_timing,
    static const uint8_t delays[4] = {0, 1, 2, 8};
    int taken[4] = {0, 0, 0, 0};
    for (int n = 0; n < RUNS; n++) {
        const int i = n & 3;
        quiet();
        SPU_KEY_ON_LOW = 2;
        samples(delays[i]);
        // One of two writes this far apart can be lost at any time, not both.
        ENVX(1) = 0x4000;
        const uint16_t start = CLOCK;
        while ((uint16_t)(CLOCK - start) < 40);
        ENVX(1) = 0x4000;
        samples(12);
        taken[i] += ENVX(1) >= 0x4000;
    }
    ramsyscall_printf("OBS spu-key-timing ENVX written after 0, 1, 2, 8 samples: %d, %d, %d, %d of %d\n", taken[0],
                      taken[1], taken[2], taken[3], RUNS / 4);
    cester_assert_int_eq(0, taken[0]);
    cester_assert_int_eq(0, taken[1]);
    cester_assert_int_eq(0, taken[2]);
    cester_assert_int_eq(RUNS / 4, taken[3]);
)

CESTER_TEST(the_slowest_exponential_rises_overflow, spu_key_timing,
    static const uint8_t rates[4] = {0x74, 0x78, 0x7b, 0x7c};
    int envelope[4];
    int sweep[4];
    quiet();
    for (int i = 0; i < 4; i++) {
        SPU_VOICES[1 + i].adsrLo = 0x80ff | (rates[i] << 8);
        SPU_VOICES[1 + i].volumeLeft = 0x3800;
    }
    SPU_KEY_ON_LOW = 0x1e;
    samples(20);
    for (int n = 0; n < 2; n++) {
        for (int i = 0; i < 4; i++) ENVX(1 + i) = 0x7000;
        samples(1);
    }
    for (int i = 0; i < 4; i++) SPU_VOICES[1 + i].volumeLeft = 0xc000 | rates[i];
    samples(640);
    for (int i = 0; i < 4; i++) {
        envelope[i] = ENVX(1 + i) - 0x7000;
        sweep[i] = VOLX_LEFT(1 + i) - 0x7000;
        SPU_VOICES[1 + i].volumeLeft = 0;
        SPU_VOICES[1 + i].adsrLo = 0x2cff;
    }
    for (int i = 0; i < 4; i++) {
        ramsyscall_printf("OBS spu-key-timing rate %x: envelope +%d, sweep +%d\n", rates[i], envelope[i], sweep[i]);
    }
    // 20 steps of 7 and of 4 at shift 30, 10 of 7 at 31, and at most one at 29.
    cester_assert_int_ge(envelope[0], 0);
    cester_assert_int_le(envelope[0], 7);
    cester_assert_int_ge(sweep[0], 0);
    cester_assert_int_le(sweep[0], 7);
    cester_assert_int_ge(envelope[1], 19 * 7);
    cester_assert_int_le(envelope[1], 23 * 7);
    cester_assert_int_ge(sweep[1], 19 * 7);
    cester_assert_int_le(sweep[1], 23 * 7);
    cester_assert_int_ge(envelope[2], 19 * 4);
    cester_assert_int_le(envelope[2], 23 * 4);
    cester_assert_int_ge(sweep[2], 19 * 4);
    cester_assert_int_le(sweep[2], 23 * 4);
    cester_assert_int_ge(envelope[3], 9 * 7);
    cester_assert_int_le(envelope[3], 12 * 7);
    cester_assert_int_ge(sweep[3], 9 * 7);
    cester_assert_int_le(sweep[3], 12 * 7);
)
