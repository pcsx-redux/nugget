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

// SPUCNT bit 14, mute. It takes the voices out of what comes after them, the mix and the
// reverb input, from one sample to the next. The voice itself goes on: the capture buffer
// of voice 1 stays full.
//
// The reverb unit is set up as a tape: with all other volumes 0, [mLSAME] gets the left
// input unchanged, one halfword for each 22.05kHz step, and everything else is written just
// ahead of it. The voice plays a constant, so the tape shows when it was heard.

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

#include "../spu-dma-write.h"
#include "../spu-test-util.h"

#define BASE 0xfc00u
#define TAPE 4096
#define SAMPLE 0x2000u
#define CAPTURE_VOICE_1 0x0800u
#define CAPTURE_SIZE 512

// clang-format off

CESTER_BODY(
static int16_t s_tape[TAPE] __attribute__((aligned(4)));
static int16_t s_capture[CAPTURE_SIZE] __attribute__((aligned(4)));
static uint16_t s_block[32] __attribute__((aligned(4)));

// Voice 1 plays into an erased, running tape.
static void setup(unsigned pitch) {
    volatile uint16_t *registers = (volatile uint16_t *)SPU_REVERB;
    DPCR |= 0x000b0000;
    SPU_CTRL = 0xc000;
    SPU_VOL_MAIN_LEFT = 0;
    SPU_VOL_MAIN_RIGHT = 0;
    SPU_REVERB_LEFT = 0;
    SPU_REVERB_RIGHT = 0;
    SPU_PITCH_MOD_LOW = 0;
    SPU_PITCH_MOD_HIGH = 0;
    SPU_NOISE_EN_LOW = 0;
    SPU_NOISE_EN_HIGH = 0;
    SPU_REVERB_EN_LOW = 2;
    SPU_REVERB_EN_HIGH = 0;
    SPU_RAM_DTC = 4;
    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xffff;
    for (int i = 0; i < 24; i++) SPU_VOICES[i].sampleRate = 0;
    for (int i = 0; i < 32; i++) s_block[i] = (i & 7) ? 0x4444 : 0x0701;
    spu_dma_write(SAMPLE, s_block, sizeof(s_block));
    for (int i = 0; i < 32; i++) registers[i] = i < 10 || i >= 30 ? 0 : 1;
    registers[2] = 0x7fff;  // vIIR
    registers[10] = 0;      // mLSAME
    registers[30] = 0x7fff; // vLIN
    SPU_VOICES[1].volumeLeft = 0x3fff;
    SPU_VOICES[1].volumeRight = 0x3fff;
    SPU_VOICES[1].sampleRate = pitch;
    SPU_VOICES[1].sampleStartAddr = SAMPLE >> 3;
    SPU_VOICES[1].sampleRepeatAddr = SAMPLE >> 3;
    SPU_VOICES[1].adsrLo = 0x000f;
    SPU_VOICES[1].adsrHi = 0x0000;
    lines(1500);
    SPU_REVERB_ADDR = BASE;
    SPU_CTRL = 0xc080;
    lines(6000);
    SPU_KEY_ON_LOW = 2;
    lines(600);
}

// A mute of 200 lines is about 280 steps of the tape. The reverb input filter is 20 steps long.
static void checkGap(const char *name) {
    int before = 0, silent = 0, rising = 0, after = 0, i = 0;
    SPU_CTRL = 0x8080;
    lines(200);
    SPU_CTRL = 0xc080;
    lines(200);
    SPU_CTRL = 0xc000;
    lines(20);
    spu_dma_read(BASE << 3, s_tape, sizeof(s_tape));
    while (i < TAPE && s_tape[i] == 0) i++;
    const int full = i + 100 < TAPE ? s_tape[i + 100] : 0;
    while (i < TAPE && s_tape[i] != 0) before++, i++;
    while (i < TAPE && s_tape[i] == 0) silent++, i++;
    for (; i < TAPE && s_tape[i] != 0; i++) {
        if (s_tape[i] == full) after++;
        else rising++;
    }
    ramsyscall_printf("OBS spu-mute %s: level %d, %d before, %d silent, %d rising, %d after\n", name, full, before,
                      silent, rising, after);
    cester_assert_int_ge(full, 0x1000);
    cester_assert_int_ge(before, 700);
    cester_assert_int_ge(silent, 240);
    cester_assert_int_le(silent, 300);
    cester_assert_int_le(rising, 60);
    cester_assert_int_ge(after, 200);
}
)

CESTER_TEST(mute_takes_the_voice_out_of_the_reverb_input, spu_mute,
    setup(0x1000);
    checkGap("pitch 1000h");
)

// At this pitch the interpolation holds a sample for 32 output samples. The gate is behind it.
CESTER_TEST(the_edges_are_as_sharp_at_a_low_pitch, spu_mute,
    setup(0x0200);
    checkGap("pitch 0200h");
)

CESTER_TEST(the_capture_buffer_stays_full, spu_mute,
    setup(0x1000);
    SPU_CTRL = 0x8000;
    lines(600);
    spu_dma_read(CAPTURE_VOICE_1, s_capture, sizeof(s_capture));
    int low = 0;
    for (int i = 0; i < CAPTURE_SIZE; i++) low += s_capture[i] < 0x1000;
    ramsyscall_printf("OBS spu-mute capture: %d low of %d\n", low, CAPTURE_SIZE);
    SPU_CTRL = 0xc000;
    cester_assert_int_eq(0, low);
)
