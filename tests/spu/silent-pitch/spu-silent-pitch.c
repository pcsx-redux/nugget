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

// A voice whose envelope has ended still reads its sample, at the pitch in its register
// as it is now: a new pitch counts, pitch 0 stops the readout, and so does pitch
// modulation. Seen through the SPU interrupt, which comes once for each lap of a loop.
//
// Passes on SCPH-1000, SCPH-1001, SCPH-5501 and SCPH-7001.

#include <stdint.h>

#include "common/hardware/counters.h"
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

#define LOOP_ADDR 0x1080u
#define LEVEL_ADDR 0x1100u
#define PARKED_ADDR 0x3000u
// One lap of eight blocks at pitch 1000h, in eighths of a CPU clock.
#define LAP (8 * 28 * 768 / 8)

// clang-format off

CESTER_BODY(
// spu_dma_write() takes 64 bytes at a time.
static uint16_t s_blocks[12 * 8] __attribute__((aligned(4)));

static void restart(void) {
    COUNTERS[2].mode = 0x0200;
}

static unsigned now(void) {
    return COUNTERS[2].value & 0xffff;
}

// Eighths of a clock from restart() to the interrupt, or 0 if none came in 65000.
static unsigned waitIRQ(void) {
    SPU_CTRL = 0xc040;
    unsigned t = 0;
    while (t < 65000) {
        t = now();
        if (SPU_STATUS & 0x40) return t;
    }
    return 0;
}

// SPUSTAT follows within a sample. Returns 0 if it does not.
static int ack(void) {
    SPU_CTRL = 0xc000;
    for (int i = 0; i < 10000; i++) {
        if (!(SPU_STATUS & 0x40)) return 1;
    }
    return 0;
}

// Voice 1 on the loop, keyed off and down to 0. Voice 0 plays a constant.
static int silence(void) {
    DPCR |= 0x000b0000;
    SPU_CTRL = 0xc000;
    SPU_RAM_DTC = 4;
    SPU_VOL_MAIN_LEFT = 0;
    SPU_VOL_MAIN_RIGHT = 0;
    SPU_PITCH_MOD_LOW = 0;
    SPU_NOISE_EN_LOW = 0;
    SPU_REVERB_EN_LOW = 0;
    // No other voice and not the reverb unit may read the loop.
    spu_park_reverb();
    spu_park_voices(PARKED_ADDR);
    for (int i = 0; i < 12 * 8; i++) s_blocks[i] = i < 64 || i >= 9 * 8 ? 0 : 0x4444;
    s_blocks[0] = 0x0600;
    s_blocks[7 * 8] = 0x0300;
    s_blocks[8 * 8] = 0x0700;
    spu_dma_write(LOOP_ADDR, s_blocks, sizeof(s_blocks));
    for (int voice = 0; voice < 2; voice++) {
        SPU_VOICES[voice].volumeLeft = 0;
        SPU_VOICES[voice].volumeRight = 0;
        SPU_VOICES[voice].sampleRate = 0x1000;
        SPU_VOICES[voice].sampleStartAddr = (voice ? LOOP_ADDR : LEVEL_ADDR) >> 3;
        SPU_VOICES[voice].adsrLo = 0x000f;
        SPU_VOICES[voice].adsrHi = 0x0000;
    }
    SPU_IRQ_ADDR = (LOOP_ADDR + 4 * 16) >> 3;
    SPU_KEY_ON_LOW = 3;
    for (volatile int i = 0; i < 100000; i++);
    SPU_KEY_OFF_LOW = 2;
    for (volatile int i = 0; i < 100000; i++);
    return SPU_VOICES[1].currentVolume == 0 && SPU_VOICES[0].currentVolume != 0;
}

// From one interrupt to the next, or 0 without one. The first one is thrown away: enabled inside the block
// that matches, it comes at once.
static unsigned lap(void) {
    unsigned time = 0;
    restart();
    for (int i = 0; i < 3; i++) {
        if (!ack()) return 0;
        time = waitIRQ();
        if (!time) return 0;
        restart();
        // Out of the block that matched.
        while (now() < LAP / 3);
    }
    return time;
}

static int isAbout(unsigned value, unsigned expected) {
    return value >= expected - expected / 32 && value <= expected + expected / 32;
}
)

CESTER_TEST(a_silent_voice_takes_a_new_pitch, spu_silent_pitch,
    cester_assert_int_ne(0, silence());
    const unsigned at1000 = lap();
    SPU_VOICES[1].sampleRate = 0x2000;
    const unsigned at2000 = lap();
    SPU_VOICES[1].sampleRate = 0x0800;
    const unsigned at0800 = lap();
    ramsyscall_printf("OBS spu-silent-pitch 1000h %d 2000h %d 0800h %d\n", at1000, at2000, at0800);
    cester_assert_int_ne(0, isAbout(at1000, LAP));
    cester_assert_int_ne(0, isAbout(at2000, LAP / 2));
    cester_assert_int_ne(0, isAbout(at0800, LAP * 2));
)

CESTER_TEST(pitch_0_stops_a_silent_voice, spu_silent_pitch,
    cester_assert_int_ne(0, silence());
    const unsigned before = lap();
    restart();
    while (now() < LAP / 3);
    SPU_VOICES[1].sampleRate = 0;
    const int acknowledged = ack();
    restart();
    const unsigned stopped = waitIRQ();
    SPU_VOICES[1].sampleRate = 0x1000;
    restart();
    const unsigned resumed = waitIRQ();
    ramsyscall_printf("OBS spu-silent-pitch before %d stopped %d resumed %d\n", before, stopped, resumed);
    cester_assert_int_ne(0, isAbout(before, LAP));
    cester_assert_int_ne(0, acknowledged);
    cester_assert_int_eq(0, stopped);
    cester_assert_int_ne(0, resumed);
    cester_assert_int_lt(resumed, LAP * 3 / 4);
)

// Voice 0 is at about 4000h, half of full scale: the pitch goes up by half.
CESTER_TEST(a_silent_voice_is_modulated, spu_silent_pitch,
    cester_assert_int_ne(0, silence());
    SPU_PITCH_MOD_LOW = 2;
    const unsigned modulated = lap();
    SPU_PITCH_MOD_LOW = 0;
    const unsigned plain = lap();
    ramsyscall_printf("OBS spu-silent-pitch modulated %d plain %d\n", modulated, plain);
    cester_assert_int_ne(0, isAbout(modulated, LAP * 2 / 3));
    cester_assert_int_ne(0, isAbout(plain, LAP));
)
