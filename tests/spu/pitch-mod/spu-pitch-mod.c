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
// The pitch step of a modulated voice, checked sample by sample through the
// capture rings:
//
//   factor = (output of the voice below + 8000h) AND NOT 1
//   step   = min(((signed pitch) * factor SAR 15) AND FFFFh, 3FFFh)
//
// Voices 1 and 2 play the same full scale noise. The voice 1 ring shows what
// voice 2 feeds to voice 3, and the voice 3 ring is compared with a model of the
// readout. A step that is wrong by one adds up, and moves the interpolation index
// within a few samples.
//
// Passes on SCPH-1000, SCPH-1001, SCPH-5501 and SCPH-9002.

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
#include "tests/spu/spu-voice-model.h"

#define UPLOAD_ADDR 0x1080u
#define MOD_BLOCKS 24
#define BLOCKS 128
#define CARRIER_BLOCKS (BLOCKS - MOD_BLOCKS)
#define CARRIER_ADDR (UPLOAD_ADDR + MOD_BLOCKS * 16)

// clang-format off

CESTER_BODY(
static uint8_t s_data[BLOCKS * 16] __attribute__((aligned(4)));
static int16_t s_carrier[CARRIER_BLOCKS * 28];
static int16_t s_modulator[512] __attribute__((aligned(4)));
static int16_t s_capture[512] __attribute__((aligned(4)));

static void setVoice(int voice, uint32_t addr, uint16_t pitch) {
    SPU_VOICES[voice].sampleRate = pitch;
    SPU_VOICES[voice].sampleStartAddr = addr >> 3;
    SPU_VOICES[voice].adsrLo = 0x00ff;
    SPU_VOICES[voice].adsrHi = 0x1fc0;
    SPU_VOICES[voice].volumeLeft = 0;
    SPU_VOICES[voice].volumeRight = 0;
}

static uint32_t step(uint16_t pitch, int modulator) {
    const int factor = (modulator + 0x8000) & ~1;
    const uint32_t v = (((int16_t)pitch * factor) >> 15) & 0xffff;
    return v > 0x3fff ? 0x3fff : v;
}

// Mismatches when the readout's first step comes at ring sample `first`.
static int mismatches(uint16_t pitch, int first) {
    int bad = 0;
    // The window starts with four samples, the newest of them at the pitch counter.
    uint32_t counter = 3 << 12;
    for (int n = first; n < 512; n++) {
        const unsigned newest = counter >> 12;
        if (newest >= CARRIER_BLOCKS * 28) return 512;
        if (n >= first + 4) {
            const int v = spu_gauss(&s_carrier[newest], (counter >> 4) & 0xff);
            // The envelope is at 7FFFh until its first decay step, which comes at any time.
            if (s_capture[n] != v * 0x7ff7 >> 15 && (n >= first + 24 || s_capture[n] != v * 0x7fff >> 15)) bad++;
        }
        if (bad > 32) return bad;
        counter += step(pitch, s_modulator[n]);
    }
    return bad;
}

static int play(uint16_t pitch) {
    DPCR |= 0x000b0000;
    SPU_VOL_MAIN_LEFT = 0;
    SPU_VOL_MAIN_RIGHT = 0;
    SPU_PITCH_MOD_LOW = 0;
    SPU_NOISE_EN_LOW = 0;
    SPU_REVERB_EN_LOW = 0;
    SPU_REVERB_EN_HIGH = 0;
    SPU_REVERB_ADDR = 0xffff;
    SPU_RAM_DTC = 4;
    SPU_CTRL = 0xc000;
    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xffff;
    for (volatile int i = 0; i < 300000; i++);

    uint32_t random = 0x2468ace1;
    for (int b = 0; b < BLOCKS; b++) {
        s_data[b * 16] = b < MOD_BLOCKS ? 0 : 1;
        s_data[b * 16 + 1] = b == MOD_BLOCKS - 1 || b == BLOCKS - 1 ? 7 : 0;
        for (int i = 2; i < 16; i++) s_data[b * 16 + i] = spu_random(&random) >> 11;
    }
    spu_adpcm_decode(&s_data[MOD_BLOCKS * 16], CARRIER_BLOCKS, 0, 0, s_carrier);
    spu_dma_write(UPLOAD_ADDR, s_data, sizeof(s_data));

    SPU_PITCH_MOD_LOW = 1 << 3;
    setVoice(1, UPLOAD_ADDR, 0x1000);
    setVoice(2, UPLOAD_ADDR, 0x1000);
    setVoice(3, CARRIER_ADDR, pitch);
    // Key on at the start of the rings, then read each half while the other one is
    // being written.
    int ran = spu_wait_half(1) && spu_wait_half(0);
    SPU_KEY_ON_LOW = 0x000e;
    ran = ran && spu_wait_half(1);
    spu_read_ring(0x0800, &s_modulator[0]);
    spu_read_ring(0x0c00, &s_capture[0]);
    ran = ran && spu_wait_half(0);
    spu_read_ring(0x0a00, &s_modulator[256]);
    spu_read_ring(0x0e00, &s_capture[256]);
    SPU_KEY_OFF_LOW = 0x000e;
    SPU_PITCH_MOD_LOW = 0;

    int best = 512;
    int bestFirst = 0;
    for (int first = 0; first < 16; first++) {
        const int bad = mismatches(pitch, first);
        if (bad < best) {
            best = bad;
            bestFirst = first;
        }
    }
    ramsyscall_printf("OBS spu-pitch-mod pitch=%04x first=%d mismatches=%d\n", pitch, bestFirst, best);
    // The modulator has to be loud for any of this to mean something.
    int peak = 0;
    for (int n = 0; n < 512; n++) peak = s_modulator[n] > peak ? s_modulator[n] : peak;
    return ran && peak > 0x4000 ? best : -1;
}
)

// One bit set in the pitch: bit 0 of the modulator never reaches the step.
CESTER_TEST(single_bit_pitches, spu_pitch_mod,
    cester_assert_int_eq(0, play(0x0800));
    cester_assert_int_eq(0, play(0x1000));
    cester_assert_int_eq(0, play(0x2000));
)

// Pitch 0 holds one sample, and pitch 1 takes a step of 0 whenever the modulator is negative.
CESTER_TEST(a_step_of_0_stops_the_readout, spu_pitch_mod,
    cester_assert_int_eq(0, play(0x0000));
    cester_assert_int_eq(0, play(0x0001));
)

CESTER_TEST(modulator_bit_0_is_ignored, spu_pitch_mod,
    cester_assert_int_eq(0, play(0x1235));
    cester_assert_int_eq(0, play(0x2aab));
    cester_assert_int_eq(0, play(0x3000));
    cester_assert_int_eq(0, play(0x3fff));
)

CESTER_TEST(pitch_saturates_after_the_multiplication, spu_pitch_mod,
    cester_assert_int_eq(0, play(0x4000));
    cester_assert_int_eq(0, play(0x5a5a));
    cester_assert_int_eq(0, play(0x7fff));
)

CESTER_TEST(pitch_is_signed, spu_pitch_mod,
    cester_assert_int_eq(0, play(0x8000));
    cester_assert_int_eq(0, play(0x9000));
    cester_assert_int_eq(0, play(0xc000));
    cester_assert_int_eq(0, play(0xffff));
)
