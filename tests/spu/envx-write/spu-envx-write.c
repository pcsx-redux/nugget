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

// Writes to ENVX, and what paces the volume sweeps.
//
// The envelope goes on from a written level, in the phase it is in. A voice released down to 0 is
// still in its release, so a write brings it back and it fades again. One that was ended by an
// end block without repeat, or by switching the SPU off, stays at 0. A negative level is kept and
// turns the sample over, until a release step ends it.
//
// Envelopes and volume sweeps, main volume's included, step on one free-running counter: with
// the same rate they step on the same samples, whenever each was started.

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
#define CAPTURE_VOICE_1 0x0800u
#define CAPTURE_SIZE 512

// Linear increase, a step every 64 samples.
#define SWEEP (0x8000 | (0x11 << 2))

// clang-format off

CESTER_BODY(
static uint16_t s_block[32] __attribute__((aligned(4)));
static int16_t s_capture[CAPTURE_SIZE] __attribute__((aligned(4)));

// Voice 1 holds a level of about 4000h.
static void setup(uint16_t adsrHi) {
    DPCR |= 0x000b0000;
    SPU_CTRL = 0xc000;
    SPU_VOL_MAIN_LEFT = 0;
    SPU_VOL_MAIN_RIGHT = 0;
    SPU_PITCH_MOD_LOW = 0;
    SPU_PITCH_MOD_HIGH = 0;
    SPU_NOISE_EN_LOW = 0;
    SPU_NOISE_EN_HIGH = 0;
    SPU_RAM_DTC = 4;
    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xffff;
    for (int i = 0; i < 32; i++) s_block[i] = (i & 7) ? 0x4444 : 0x0700;
    spu_dma_write(SAMPLE, s_block, sizeof(s_block));
    for (int i = 1; i < 4; i++) {
        SPU_VOICES[i].volumeLeft = 0;
        SPU_VOICES[i].volumeRight = 0;
        SPU_VOICES[i].sampleRate = 0x1000;
        SPU_VOICES[i].sampleStartAddr = SAMPLE >> 3;
        SPU_VOICES[i].adsrLo = 0x00ff;
        SPU_VOICES[i].adsrHi = 0;
    }
    lines(20);
    SPU_VOICES[1].adsrHi = adsrHi;
    SPU_KEY_ON_LOW = 2;
    lines(100);
}

// The SPU can put its own level back over a write that comes while it updates the voice. That was
// seen once in 45 writes, so this one is repeated some cycles later.
static void writeEnvx(uint16_t level) {
    ENVX(1) = level;
    for (volatile int i = 0; i < 10; i++);
    ENVX(1) = level;
}

// The level voice 1 is heard at, from its capture buffer.
static int heard(void) {
    lines(200);
    spu_dma_read(CAPTURE_VOICE_1, s_capture, sizeof(s_capture));
    return s_capture[CAPTURE_SIZE / 2];
}
)

CESTER_TEST(a_held_level, spu_envx_write,
    setup(0x1fdf);
    const int full = heard();
    writeEnvx(0x2000);
    const int quarter = heard();
    const int quarterEnvx = ENVX(1);
    writeEnvx(0x9000);
    const int negative = heard();
    const int negativeEnvx = ENVX(1);
    ramsyscall_printf("OBS spu-envx-write held: full %d, 2000h %d (%x), 9000h %d (%x)\n", full, quarter, quarterEnvx,
                      negative, negativeEnvx);
    cester_assert_int_ge(full, 0x3f00);
    cester_assert_int_eq(0x2000, quarterEnvx);
    cester_assert_int_ge(quarter, full / 4 - 8);
    cester_assert_int_le(quarter, full / 4 + 8);
    cester_assert_int_eq(0x9000, negativeEnvx);
    cester_assert_int_ge(negative, -full * 7 / 8 - 8);
    cester_assert_int_le(negative, -full * 7 / 8 + 8);
)

// Release, linear, 8 every other sample: 1.4 steps a line.
CESTER_TEST(an_ended_voice_comes_back, spu_envx_write,
    setup(0x1fcc);
    SPU_VOICES[1].adsrHi = 0x1fc8;
    SPU_KEY_OFF_LOW = 2;
    lines(1200);
    const int before = ENVX(1);
    SPU_VOICES[1].adsrHi = 0x1fcc;
    writeEnvx(0x6000);
    lines(1);
    const int start = ENVX(1);
    lines(100);
    const int later = ENVX(1);
    writeEnvx(0x9000);
    lines(3);
    const int negative = ENVX(1);
    ramsyscall_printf("OBS spu-envx-write ended: %x, then %x, 100 lines later %x, negative %x\n", before, start, later,
                      negative);
    cester_assert_int_eq(0, before);
    cester_assert_int_ge(start, 0x5fc0);
    cester_assert_int_le(start, 0x6000);
    cester_assert_int_ge(start - later, 0x440);
    cester_assert_int_le(start - later, 0x490);
    cester_assert_int_eq(0, negative);
)

CESTER_TEST(a_killed_voice_does_not_come_back, spu_envx_write,
    setup(0x1fcc);
    const int playsFirst = ENVX(1);
    SPU_CTRL = 0x4000;
    lines(3);
    SPU_CTRL = 0xc000;
    lines(3);
    writeEnvx(0x6000);
    lines(3);
    const int switchedOff = ENVX(1);
    // The same sample with the end flag, and no repeat.
    s_block[0] = s_block[8] = 0x0100;
    spu_dma_write(SAMPLE + 0x100, s_block, sizeof(s_block));
    SPU_VOICES[1].sampleStartAddr = (SAMPLE + 0x100) >> 3;
    SPU_KEY_ON_LOW = 2;
    // The sample is 28 long, 10 lines, and starts within 3.
    lines(6);
    const int playsAgain = ENVX(1);
    lines(94);
    writeEnvx(0x6000);
    lines(3);
    const int ended = ENVX(1);
    ramsyscall_printf("OBS spu-envx-write killed: from %x, switched off %x, from %x, end block %x\n", playsFirst,
                      switchedOff, playsAgain, ended);
    cester_assert_int_ne(0, playsFirst);
    cester_assert_int_ne(0, playsAgain);
    cester_assert_int_eq(0, switchedOff);
    cester_assert_int_eq(0, ended);
)

// The clock runs at an 8th of the CPU clock: a sample is 96, a step 6144.
CESTER_TEST(sweeps_step_together, spu_envx_write,
    int apart = 0;
    for (int n = 0; n < 8; n++) {
        setup(0x1fdf);
        SPU_VOICES[3].adsrLo = 0x44f0;
        SPU_KEY_ON_LOW = 8;
        lines(10 + n);
        SPU_VOICES[1].volumeLeft = SWEEP;
        for (volatile int i = 0; i < 40 * n; i++);
        SPU_VOICES[2].volumeLeft = SWEEP;
        for (volatile int i = 0; i < 97 * n; i++);
        SPU_VOL_MAIN_LEFT = SWEEP;
        lines(60);
        const uint16_t level[4] = {VOLX_LEFT(1), VOLX_LEFT(2), ENVX(3), MAIN_VOLX_LEFT};
        int at[4] = {-1, -1, -1, -1};
        *(volatile uint32_t *)0x1f801124 = 0x0200;
        while (CLOCK < 9000) {
            if (at[0] < 0 && VOLX_LEFT(1) != level[0]) at[0] = CLOCK;
            if (at[1] < 0 && VOLX_LEFT(2) != level[1]) at[1] = CLOCK;
            if (at[2] < 0 && ENVX(3) != level[2]) at[2] = CLOCK;
            if (at[3] < 0 && MAIN_VOLX_LEFT != level[3]) at[3] = CLOCK;
        }
        SPU_VOL_MAIN_LEFT = 0;
        ramsyscall_printf("OBS spu-envx-write steps %d: %d %d %d %d\n", n, at[0], at[1], at[2], at[3]);
        for (int i = 1; i < 4; i++) {
            // The first of the four can come just before the clock starts, and its next is a step later.
            int distance = at[i] - at[0];
            if (distance > 3072) distance -= 6144;
            if (distance < -3072) distance += 6144;
            if (at[0] < 0 || at[i] < 0 || distance > 150 || distance < -150) apart++;
        }
    }
    cester_assert_int_eq(0, apart);
)
