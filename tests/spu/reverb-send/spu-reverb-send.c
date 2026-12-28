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

// When a voice feeds the reverb unit. The send bit (EON) counts at every sample, not
// at key-on. SPUCNT bit 7 does not matter to the send either, it only stops the writes
// to the work area.
//
// The unit is set up as a tape: with all other volumes 0, [mLSAME] gets the left input
// unchanged, one halfword for each 22.05kHz step, and everything else is written just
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

// clang-format off

CESTER_BODY(
static int16_t s_tape[TAPE] __attribute__((aligned(4)));
static uint16_t s_block[32] __attribute__((aligned(4)));

static void readTape(void) {
    SPU_CTRL = 0xc000;
    lines(20);
    spu_dma_read(BASE << 3, s_tape, sizeof(s_tape));
}

// Silent, with an erased tape running.
static void setup(void) {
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
    SPU_REVERB_EN_LOW = 0;
    SPU_REVERB_EN_HIGH = 0;
    SPU_RAM_DTC = 4;
    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xffff;
    for (int i = 0; i < 32; i++) s_block[i] = (i & 7) ? 0x4444 : 0x0701;
    spu_dma_write(SAMPLE, s_block, sizeof(s_block));
    for (int i = 0; i < 32; i++) registers[i] = i < 10 || i >= 30 ? 0 : 1;
    registers[2] = 0x7fff;  // vIIR
    registers[10] = 0;      // mLSAME
    registers[30] = 0x7fff; // vLIN
    SPU_VOICES[0].volumeLeft = 0x3fff;
    SPU_VOICES[0].volumeRight = 0x3fff;
    SPU_VOICES[0].sampleRate = 0x1000;
    SPU_VOICES[0].sampleStartAddr = SAMPLE >> 3;
    SPU_VOICES[0].sampleRepeatAddr = SAMPLE >> 3;
    SPU_VOICES[0].adsrLo = 0x000f;
    SPU_VOICES[0].adsrHi = 0x0000;
    lines(1500);
    SPU_REVERB_ADDR = BASE;
    SPU_CTRL = 0xc080;
    lines(6000);
}

// Halfwords of tape the voice was heard on.
static int heard(const char *name) {
    int count = 0;
    readTape();
    for (int i = 0; i < TAPE; i++) count += s_tape[i] > 0x1000;
    ramsyscall_printf("OBS spu-reverb-send %s: %d\n", name, count);
    return count;
}
)

// 600 lines are about 840 steps.
CESTER_TEST(the_send_starts_when_eon_is_set, spu_reverb_send,
    setup();
    SPU_KEY_ON_LOW = 1;
    lines(600);
    SPU_REVERB_EN_LOW = 1;
    lines(600);
    const int count = heard("EON after key-on");
    cester_assert_int_ge(count, 800);
    cester_assert_int_le(count, 900);
)

CESTER_TEST(the_send_stops_when_eon_is_cleared, spu_reverb_send,
    setup();
    SPU_REVERB_EN_LOW = 1;
    lines(8);
    SPU_KEY_ON_LOW = 1;
    lines(600);
    SPU_REVERB_EN_LOW = 0;
    lines(600);
    const int count = heard("EON cleared");
    cester_assert_int_ge(count, 800);
    cester_assert_int_le(count, 900);
)

CESTER_TEST(bit_7_at_key_on_does_not_matter, spu_reverb_send,
    setup();
    SPU_REVERB_EN_LOW = 1;
    SPU_CTRL = 0xc000;
    lines(8);
    SPU_KEY_ON_LOW = 1;
    lines(600);
    SPU_CTRL = 0xc080;
    lines(600);
    const int count = heard("bit 7 after key-on");
    cester_assert_int_ge(count, 800);
    cester_assert_int_le(count, 900);
)

CESTER_TEST(no_send_without_eon, spu_reverb_send,
    setup();
    SPU_KEY_ON_LOW = 1;
    lines(1200);
    const int count = heard("no EON");
    // The same note goes on, and is heard with the bit set.
    SPU_REVERB_EN_LOW = 1;
    SPU_CTRL = 0xc080;
    lines(600);
    const int after = heard("EON after that");
    cester_assert_int_eq(0, count);
    cester_assert_int_ge(after, 800);
)
