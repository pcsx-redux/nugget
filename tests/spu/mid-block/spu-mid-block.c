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

// A start or repeat address counts 8 bytes and a block has 16, so the lowest bit of the register is the middle of
// a block. A voice sent there leaves out the first half and the halfword at + 8, plays the 12 samples of the three
// halfwords after that, and goes on with the next block. The halfword at + 8 is the header for the first four of
// them, and for the interrupt when the voice gets there. After that it is the block's own.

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

#include "../spu-dma-write.h"
#include "../spu-voice-model.h"

#define ADDR 0x2000u
#define BLOCKS 16
#define COMPARED 120
#define PARKED 0x3000u
// The register's value for a block, or for the middle of it.
#define AT(block) ((ADDR >> 3) + (block) * 2)
#define MIDDLE(block) (AT(block) + 1)

// clang-format off

CESTER_BODY(
static uint8_t s_data[BLOCKS * 16] __attribute__((aligned(4)));
static int16_t s_expected[(BLOCKS + 8) * 28];
static int16_t s_capture[256] __attribute__((aligned(4)));
static int s_count;

// Random samples, and filters from 0 to 4. Block `end` jumps to the repeat address.
static void upload(int end) {
    uint32_t seed = 0x13572468;
    for (int b = 0; b < BLOCKS; b++) {
        uint8_t *block = &s_data[b * 16];
        for (int i = 2; i < 16; i++) block[i] = spu_random(&seed) >> 11;
        block[0] = (b % 5) << 4 | (3 + b % 3);
        block[1] = b == end || b == BLOCKS - 1 ? 3 : 0;
        // A loop start in the middle would move the repeat address.
        block[9] &= ~4;
    }
    spu_dma_write(ADDR, s_data, sizeof(s_data));
    s_count = 0;
}

// Adds `groups` halfwords of a block to what is expected, with the header at `header`.
static void expect(int block, int header, int first, int groups) {
    uint8_t piece[16];
    int16_t samples[28];
    piece[0] = s_data[block * 16 + header];
    piece[1] = 0;
    for (int i = 0; i < 14; i++) piece[2 + i] = i < groups * 2 ? s_data[block * 16 + first + i] : 0;
    const int old = s_count ? s_expected[s_count - 1] : 0;
    const int older = s_count ? s_expected[s_count - 2] : 0;
    spu_adpcm_decode(piece, 1, old, older, samples);
    for (int i = 0; i < groups * 4; i++) s_expected[s_count++] = samples[i];
}

// The first four samples go by the header in the middle.
static void expectMiddle(int block) {
    expect(block, 8, 10, 1);
    expect(block, 0, 12, 2);
}

static void expectBlocks(int first, int last) {
    for (int b = first; b <= last; b++) expect(b, 0, 2, 7);
}

static void setVoice(void) {
    SPU_VOICES[1].sampleRate = 0x1000;
    SPU_VOICES[1].adsrLo = 0x00ff;
    SPU_VOICES[1].adsrHi = 0x1fc0;
}

// Plays from the register value `start` and returns how many samples are not as expected, -1 if it did not run.
static int mismatches(unsigned start, unsigned repeat) {
    setVoice();
    // An old note of silence leaves nothing in the filters.
    SPU_VOICES[1].sampleStartAddr = PARKED >> 3;
    SPU_KEY_ON_LOW = 1 << 1;
    int ran = spu_wait_half(1) && spu_wait_half(0) && spu_wait_half(1) && spu_wait_half(0);
    SPU_VOICES[1].sampleStartAddr = start;
    for (volatile int i = 0; i < 300; i++);
    SPU_KEY_ON_LOW = 1 << 1;
    for (volatile int i = 0; i < 60; i++);
    SPU_VOICES[1].sampleRepeatAddr = repeat;
    ran = ran && spu_wait_half(1);
    spu_read_ring(0x0800, s_capture);
    volatile const int16_t *capture = s_capture;
    int onset = 2;
    while (onset < 100 && capture[onset] == 0) onset++;
    if (!ran || onset >= 100) return -1;
    int bad = 0;
    // Three samples on, the attack is over.
    for (int n = 3; n < COMPARED; n++) {
        const int d = capture[onset + n] - (spu_gauss0(&s_expected[3 + n + 2]) * 0x7ff7 >> 15);
        bad += d < -9 || d > 9;
    }
    return bad;
}

static void until(uint16_t origin, unsigned ticks) { while ((uint16_t)(CLOCK - origin) < ticks); }

// Samples from a key-on to the interrupt for an address, in units of 1/96, -1 if it does not come.
static int interruptAfter(unsigned start, unsigned repeat, unsigned address) {
    SPU_CTRL = 0xc000;
    setVoice();
    SPU_VOICES[1].sampleStartAddr = PARKED >> 3;
    SPU_KEY_ON_LOW = 1 << 1;
    until(CLOCK, 9600);
    SPU_VOICES[1].sampleStartAddr = start;
    SPU_IRQ_ADDR = address;
    const uint16_t begin = edge();
    until(begin, 96 * 8 + 48);
    SPU_CTRL = 0xc040;
    until(begin, 96 * 10 + 48);
    SPU_KEY_ON_LOW = 1 << 1;
    unsigned at = 0;
    int written = 0;
    while (!(SPU_STATUS & 0x40)) {
        at = (uint16_t)(CLOCK - begin);
        // The header reads of the key-on are over by then.
        if (!written && at > 96 * 20) {
            SPU_VOICES[1].sampleRepeatAddr = repeat;
            written = 1;
        }
        if (at > 96 * 400) return -1;
    }
    SPU_CTRL = 0xc000;
    return at - (96 * 10 + 48);
}

static int near(int value, int samples) { return value > samples * 96 - 32 && value < samples * 96 + 32; }
)

CESTER_BEFORE_ALL(mid_block_tests,
    IMASK = 0;
    COUNTERS[2].mode = 0x0200;
    DPCR |= 0x000b0000;
    SPU_VOL_MAIN_LEFT = 0;
    SPU_VOL_MAIN_RIGHT = 0;
    SPU_PITCH_MOD_LOW = 0;
    SPU_PITCH_MOD_HIGH = 0;
    SPU_NOISE_EN_LOW = 0;
    SPU_REVERB_EN_LOW = 0;
    SPU_REVERB_EN_HIGH = 0;
    SPU_RAM_DTC = 4;
    SPU_CTRL = 0xc000;
    spu_park_reverb();
    spu_park_voices(PARKED);
    SPU_VOICES[1].volumeLeft = 0;
    SPU_VOICES[1].volumeRight = 0;
)

CESTER_TEST(startOfABlock, mid_block_tests,
    upload(-1);
    expectBlocks(0, 9);
    cester_assert_int_eq(0, mismatches(AT(0), AT(12)));
)

CESTER_TEST(startInTheMiddle, mid_block_tests,
    for (int b = 0; b < 3; b++) {
        upload(-1);
        expectMiddle(b);
        expectBlocks(b + 1, b + 9);
        cester_assert_int_eq(0, mismatches(MIDDLE(b), AT(12)));
    }
)

CESTER_TEST(repeatInTheMiddle, mid_block_tests,
    upload(1);
    expectBlocks(0, 1);
    expectMiddle(6);
    expectBlocks(7, 13);
    cester_assert_int_eq(0, mismatches(AT(0), MIDDLE(6)));
)

CESTER_TEST(theRepeatAddressReadsBackAsWritten, mid_block_tests,
    upload(-1);
    expectBlocks(0, 9);
    cester_assert_int_eq(0, mismatches(AT(0), MIDDLE(12)));
    cester_assert_uint_eq(MIDDLE(12), SPU_VOICES[1].sampleRepeatAddr);
)

// After a key-on the first two of the three header reads are in the middle of the block.
CESTER_TEST(interruptsAfterAKeyOn, mid_block_tests,
    upload(0);
    const int block = interruptAfter(AT(2), AT(12), AT(2));
    const int middle = interruptAfter(MIDDLE(2), AT(12), MIDDLE(2));
    const int later = interruptAfter(MIDDLE(2), AT(12), AT(2));
    ramsyscall_printf("block %d, middle %d, its block %d\n", block, middle, later);
    cester_assert_int_eq(0, s_timeouts);
    cester_assert_int_ge(block, 0);
    cester_assert_true(near(middle - block, 0));
    cester_assert_true(near(later - block, 2));
)

CESTER_TEST(interruptsAfterAJump, mid_block_tests,
    upload(0);
    const int block = interruptAfter(AT(0), AT(2), AT(2));
    const int middle = interruptAfter(AT(0), MIDDLE(2), MIDDLE(2));
    const int later = interruptAfter(AT(0), MIDDLE(2), AT(2));
    const int next = interruptAfter(AT(0), MIDDLE(2), AT(3));
    ramsyscall_printf("block %d, middle %d, its block %d, the next one %d\n", block, middle, later, next);
    cester_assert_int_eq(0, s_timeouts);
    cester_assert_int_ge(block, 0);
    cester_assert_true(near(middle - block, 0));
    cester_assert_true(near(later - block, 1));
    cester_assert_true(near(next - block, 12));
)
