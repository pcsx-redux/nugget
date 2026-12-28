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

// A voice goes by the pitch it finds at its own turn in the sample. Voice 1 has its turn near the start of a
// sample and voice 15 336 cycles later, so of two writes about 170 cycles into a sample the one to voice 15
// still counts in it, and the one to voice 1 from the next sample on.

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

#include "../spu-dma-write.h"
#include "../spu-test-util.h"

#define SAMPLE 0x20000u
#define SAMPLE_BLOCKS 16

// clang-format off

CESTER_BODY(
    static uint16_t s_data[SAMPLE_BLOCKS * 8] __attribute__((aligned(4)));
    static uint16_t now() { return (uint16_t)COUNTERS[2].value; }
    // In units of 8 cycles, 96 of them to a sample.
    static void until(uint16_t origin, unsigned ticks) { while ((uint16_t)(now() - origin) < ticks); }
    static void samples(unsigned n) { while (n--) until(now(), 96); }

    // Both voices start together at a pitch of almost 4 and are set to 1 `ticks` into a sample. How many
    // ticks later than voice 1 voice 15 comes to the end of the sample, or -9999 when something does not happen.
    static int endsLater(unsigned ticks) {
        static const uint8_t voices[2] = {1, 15};
        for (int i = 0; i < 2; i++) {
            volatile struct SPUVoice *v = &SPU_VOICES[voices[i]];
            v->volumeLeft = v->volumeRight = 0;
            v->sampleStartAddr = SAMPLE >> 3;
            v->sampleRate = 0x3fff;
            v->adsrLo = 0x000f;
            v->adsrHi = 0x1fc0;
        }
        s_timeouts = 0;
        const uint16_t start = edge();
        until(start, 40);
        SPU_KEY_ON_LOW = 0x8002;
        until(start, 96 * 40 + ticks);
        SPU_VOICES[1].sampleRate = 0x1000;
        SPU_VOICES[15].sampleRate = 0x1000;
        uint16_t end[2] = {0, 0};
        const uint16_t from = now();
        while (((!end[0]) || (!end[1])) && ((uint16_t)(now() - from) < 60000)) {
            const uint16_t endx = ENDX_LOW;
            const uint16_t t = (now() - start) | 1;
            if ((!end[0]) && (endx & 0x0002)) end[0] = t;
            if ((!end[1]) && (endx & 0x8000)) end[1] = t;
        }
        SPU_KEY_OFF_LOW = 0x8002;
        samples(16);
        if (s_timeouts || (!end[0]) || (!end[1])) return -9999;
        return (int16_t)(end[1] - end[0]);
    }
)

CESTER_BEFORE_ALL(pitch_write_tests,
    // An interrupt handler would hold up what is timed here.
    IMASK = 0;
    COUNTERS[2].mode = 0x0200;
    DPCR |= 0x000b0000;
    SPU_CTRL = 0xc000;
    SPU_VOL_MAIN_LEFT = 0;
    SPU_VOL_MAIN_RIGHT = 0;
    SPU_PITCH_MOD_LOW = 0;
    SPU_PITCH_MOD_HIGH = 0;
    SPU_NOISE_EN_LOW = 0;
    SPU_NOISE_EN_HIGH = 0;
    SPU_RAM_DTC = 4;
    for (int i = 0; i < 24; i++) SPU_VOICES[i].adsrHi = 0;
    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xffff;
    samples(100);
    for (int i = 0; i < SAMPLE_BLOCKS; i++) s_data[i * 8] = i == (SAMPLE_BLOCKS - 1) ? 0x0300 : 0;
    s_data[0] = 0x0400;
    spu_dma_write(SAMPLE, s_data, sizeof(s_data));
)

// Voice 15 leaves the fast pitch a sample before voice 1, and has 3 more to go at the slow one.
CESTER_TEST(betweenTheTurns, pitch_write_tests,
    const int later = endsLater(18);
    ramsyscall_printf("later by %d\n", later);
    cester_assert_int_ge(later, 96 * 3 - 48);
    cester_assert_int_le(later, 96 * 3 + 48);
)

// After both turns the two go on together.
CESTER_TEST(afterBothTurns, pitch_write_tests,
    const int later = endsLater(60);
    ramsyscall_printf("later by %d\n", later);
    cester_assert_int_ge(later, -48);
    cester_assert_int_le(later, 48);
)
