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

// When a voice raises IRQ9 inside a 16 byte ADPCM block. The voice reads the header again at
// every sample, so an interrupt address at the start of the block matches as long as the block
// plays, and IRQ9 comes back at every re-arm. The other address a block has, 8 bytes in, is the
// halfword with samples 12 to 15, and only matches while those are read.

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
#define PARKED 0x3000u
#define BLOCKS 8

// clang-format off

CESTER_BODY(
static uint8_t s_blocks[BLOCKS * 16] __attribute__((aligned(4)));

static void setup(void) {
    DPCR |= 0x000b0000;
    SPU_CTRL = 0xc000;
    SPU_VOL_MAIN_LEFT = 0;
    SPU_VOL_MAIN_RIGHT = 0;
    SPU_PITCH_MOD_LOW = 0;
    SPU_PITCH_MOD_HIGH = 0;
    SPU_RAM_DTC = 4;
    spu_park_reverb();
    for (int i = 0; i < BLOCKS * 16; i++) s_blocks[i] = (i & 15) > 1 ? 0x44 : 0;
    s_blocks[1] = 4;
    s_blocks[(BLOCKS - 1) * 16 + 1] = 3;
    spu_dma_write(SAMPLE, s_blocks, sizeof(s_blocks));
    spu_park_voices(PARKED);
}

// Plays the sample at a pitch of 100h, 16 output samples for each one read, and gives the first
// and the last line after the key-on at which IRQ9 came.
static void window(uint32_t address, int *first, int *last) {
    SPU_CTRL = 0xc000;
    SPU_VOICES[1].sampleRate = 0x0100;
    SPU_VOICES[1].sampleStartAddr = SAMPLE >> 3;
    SPU_IRQ_ADDR = address >> 3;
    *first = -1;
    *last = -1;
    lines(2);
    restartLines();
    SPU_KEY_ON_LOW = 2;
    SPU_CTRL = 0xc040;
    while (LINE < 450) {
        if (!(SPU_STATUS & 0x40)) continue;
        const int now = LINE;
        if (*first < 0) *first = now;
        *last = now;
        SPU_CTRL = 0xc000;
        const int until = LINE + 1;
        while (LINE < until);
        SPU_CTRL = 0xc040;
    }
    SPU_CTRL = 0xc000;
}
)

CESTER_BEFORE_ALL(spu_irq_position,
    // An interrupt handler would hold up what is timed here.
    IMASK = 0;
)

// 16 output samples are 5.7 lines.
CESTER_TEST(start_and_middle_of_a_block, spu_irq_position,
    int start, end, middle, middleEnd;
    setup();
    window(SAMPLE + 16, &start, &end);
    setup();
    window(SAMPLE + 16 + 8, &middle, &middleEnd);
    ramsyscall_printf("OBS spu-irq-position block + 0: lines %d to %d, block + 8: %d to %d\n", start, end, middle,
                      middleEnd);
    cester_assert_int_ge(start, 0);
    cester_assert_int_ge(end - start, 156);
    cester_assert_int_le(end - start, 163);
    cester_assert_int_ge(middle - start, 66);
    cester_assert_int_le(middle - start, 71);
    cester_assert_int_ge(middleEnd - middle, 20);
    cester_assert_int_le(middleEnd - middle, 25);
)
