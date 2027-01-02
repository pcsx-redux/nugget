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

// The reverb unit's arithmetic, bit for bit. The work area is filled with noise, the write
// heads go into parts of it that no other tap reads, and after some hundred steps every
// halfword written is checked against the ones it was made from.
//
// Every product keeps one bit below the result, a stage adds them up in full width, and the
// sum is halved and clamped once.
//
// Passes on SCPH-1000, SCPH-1001, SCPH-5501 and SCPH-7001.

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
#include "tests/spu/spu-voice-model.h"

// 32 regions, up to the end of RAM.
#define REGION 1024
#define AREA (32 * REGION)
#define BASE 0x70000u
#define STEPS 400
#define BLOCKS 64
#define SAMPLES (BLOCKS * 28)

// In halfwords, always a multiple of four.
#define SPOT(region, offset) ((region) * REGION + (offset) * 4)

// clang-format off

CESTER_BODY(
struct Coefficients {
    int16_t iir, comb[4], wall, apf1, apf2;
};

// Left, right.
static const int s_same[2] = {SPOT(0, 8), SPOT(1, 8)};
static const int s_diff[2] = {SPOT(2, 8), SPOT(3, 8)};
static const int s_apf1[2] = {SPOT(28, 8), SPOT(29, 8)};
static const int s_apf2[2] = {SPOT(30, 8), SPOT(31, 0)};
static const int s_sameSource[2] = {SPOT(12, 11), SPOT(13, 11)};
static const int s_diffSource[2] = {SPOT(19, 14), SPOT(18, 14)};
static const int s_comb[2][4] = {
    {SPOT(8, 9), SPOT(10, 10), SPOT(14, 12), SPOT(16, 13)},
    {SPOT(9, 9), SPOT(11, 10), SPOT(15, 12), SPOT(17, 13)},
};
static const int s_apf1Back = SPOT(8, 3);
static const int s_apf2Back = SPOT(12, 5);

static int16_t s_area[AREA] __attribute__((aligned(4)));
static uint8_t s_blocks[BLOCKS * 16] __attribute__((aligned(4)));
static int16_t s_samples[SAMPLES + 4];
static int16_t s_input[SAMPLES + 40];
static uint32_t s_random;

static void readArea(void) {
    SPU_CTRL = 0xc000;
    lines(20);
    spu_dma_read(BASE, s_area, sizeof(s_area));
}

static void quiet(void) {
    DPCR |= 0x000b0000;
    SPU_CTRL = 0xc000;
    SPU_RAM_DTC = 4;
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
    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xffff;
    lines(1500);
}

// Fills the area, runs the unit, and reads the area back.
static void run(const struct Coefficients *c, uint16_t inLeft, uint16_t inRight, int noiseShift) {
    volatile uint16_t *r = (volatile uint16_t *)SPU_REVERB;
    s_random = 0x12345678;
    for (int i = 0; i < AREA; i++) s_area[i] = noiseShift == 16 ? 0 : (int16_t)(spu_random(&s_random) >> 16) >> noiseShift;
    spu_dma_write(BASE, s_area, sizeof(s_area));
    r[0] = s_apf1Back / 4;
    r[1] = s_apf2Back / 4;
    r[2] = c->iir;
    for (int i = 0; i < 4; i++) r[3 + i] = c->comb[i];
    r[7] = c->wall;
    r[8] = c->apf1;
    r[9] = c->apf2;
    for (int side = 0; side < 2; side++) {
        r[10 + side] = s_same[side] / 4;
        r[12 + side] = s_comb[side][0] / 4;
        r[14 + side] = s_comb[side][1] / 4;
        r[16 + side] = s_sameSource[side] / 4;
        r[18 + side] = s_diff[side] / 4;
        r[20 + side] = s_comb[side][2] / 4;
        r[22 + side] = s_comb[side][3] / 4;
        // 1F801DF0h is the right input's reflection on the left, and DF2h the other one.
        r[25 - side] = s_diffSource[side] / 4;
        r[26 + side] = s_apf1[side] / 4;
        r[28 + side] = s_apf2[side] / 4;
    }
    r[30] = inLeft;
    r[31] = inRight;
    lines(20);
    SPU_REVERB_ADDR = BASE >> 3;
    SPU_CTRL = 0xc080;
    lines(330);
    readArea();
}

static int product(int a, int b) { return (a * b) >> 14; }
static int finish(int sum) { return spu_clamp16(sum >> 1); }
static int negated(int v) { return v == -0x8000 ? 0x7fff : -v; }

// `source` is what the filter takes in, `head` where it writes.
static int reflection(const struct Coefficients *c, int source, int head) {
    const int input = s_area[source] * c->wall >> 15;
    const int old = s_area[head - 1];
    // 2 does not fit: it comes out as -2, or as 0 for the lowest value.
    const int feedback = c->iir != -0x8000 ? product(old, (0x8000 - c->iir) & ~1) : old == -0x8000 ? 0 : -4 * old;
    return finish(product(input, c->iir) + feedback);
}

// Halfwords that are not what they should be, by stage.
static void check(const char *name, const struct Coefficients *c, int wrong[4]) {
    for (int i = 0; i < 4; i++) wrong[i] = 0;
    for (int side = 0; side < 2; side++) {
        for (int n = 4; n < STEPS; n++) {
            wrong[0] += s_area[s_same[side] + n] != reflection(c, s_sameSource[side] + n, s_same[side] + n);
            wrong[1] += s_area[s_diff[side] + n] != reflection(c, s_diffSource[side] + n, s_diff[side] + n);
            const int first = s_area[s_apf1[side] + n];
            const int tap1 = s_area[s_apf1[side] - s_apf1Back + n];
            const int tap2 = s_area[s_apf2[side] - s_apf2Back + n];
            int sum = product(negated(c->apf1), tap1);
            for (int i = 0; i < 4; i++) sum += product(s_area[s_comb[side][i] + n], c->comb[i]);
            wrong[2] += first != finish(sum);
            wrong[3] += s_area[s_apf2[side] + n] !=
                        finish(product(first, c->apf1) + 2 * tap1 + product(negated(c->apf2), tap2));
        }
    }
    ramsyscall_printf("OBS spu-reverb-core %s: same %d diff %d apf1 %d apf2 %d\n", name, wrong[0], wrong[1], wrong[2],
                      wrong[3]);
}

static int stages(const char *name, const struct Coefficients *c, int noiseShift) {
    int wrong[4];
    quiet();
    run(c, 0, 0, noiseShift);
    check(name, c, wrong);
    return wrong[0] + wrong[1] + wrong[2] + wrong[3];
}

// The area holds 1000h, and nothing but one coefficient is on. Its tap goes to a cell that is written in the same
// step. Returns what is stored, or 1 if the sides differ.
static int sameCell(int coefficient, int tap, const int *cell, uint16_t value, const int *result) {
    volatile uint16_t *r = (volatile uint16_t *)SPU_REVERB;
    for (int i = 0; i < AREA; i++) s_area[i] = 0x1000;
    spu_dma_write(BASE, s_area, sizeof(s_area));
    for (int i = 0; i < 32; i++) r[i] = i >= 10 && i < 30 ? SPOT(8, 0) / 4 : 0;
    r[2] = 0x7fff;
    r[coefficient] = value;
    for (int side = 0; side < 2; side++) {
        r[10 + side] = s_same[side] / 4;
        r[18 + side] = s_diff[side] / 4;
        r[26 + side] = SPOT(28 + side, 0) / 4;
        r[28 + side] = SPOT(30 + side, 0) / 4;
        if (tap >= 0) r[tap + side] = cell[side] / 4;
    }
    if (tap < 0) r[1] = SPOT(2, 0) / 4;
    lines(20);
    SPU_REVERB_ADDR = BASE >> 3;
    SPU_CTRL = 0xc080;
    lines(330);
    readArea();
    const int left = s_area[result[0] / REGION * REGION + 200];
    return left == s_area[result[1] / REGION * REGION + 200] ? left : 1;
}

static const int16_t s_taps[20] = {
    -0x0001, 0x0002, -0x000a, 0x0023, -0x0067, 0x010a, -0x0268, 0x0534, -0x0b90, 0x2806,
    0x2806, -0x0b90, 0x0534, -0x0268, 0x010a, -0x0067, 0x0023, -0x000a, 0x0002, -0x0001,
};

// The filter down to 22.05 kHz, for the output that is due when `newest` comes in.
static int filter(const int16_t *newest) {
    int sum = newest[-19];
    for (int i = 0; i < 20; i++) sum += product(s_taps[i], newest[-2 * i]);
    return sum;
}

// `voices` voices on the same noise, with these volumes, left and right.
static int input(const char *name, int voices, const uint16_t *volumes, uint16_t gain, int wall) {
    const struct Coefficients c = {0x7fff, {0, 0, 0, 0}, wall, 0, 0};
    quiet();
    s_random = 0x2468ace1;
    for (int b = 0; b < BLOCKS; b++) {
        s_blocks[b * 16] = 0;
        s_blocks[b * 16 + 1] = b == 0 ? 6 : b == BLOCKS - 1 ? 3 : 0;
        for (int i = 2; i < 16; i++) s_blocks[b * 16 + i] = spu_random(&s_random) >> 11;
    }
    spu_dma_write(0x1080, s_blocks, sizeof(s_blocks));
    spu_adpcm_decode(s_blocks, BLOCKS, 0, 0, s_samples + 4);
    for (int i = 0; i < 4; i++) s_samples[i] = s_samples[SAMPLES + i];
    for (int i = 0; i < SAMPLES; i++) {
        const int sample = spu_gauss0(&s_samples[i + 4]) * 0x7ff7 >> 15;
        int sum = 0;
        for (int v = 0; v < voices; v++) sum += product(sample, (int16_t)(volumes[v] << 1));
        s_input[i + 40] = finish(sum);
    }
    for (int i = 0; i < 40; i++) s_input[i] = s_input[SAMPLES + i];
    for (int v = 1; v <= voices; v++) {
        SPU_VOICES[v].volumeLeft = volumes[v - 1];
        SPU_VOICES[v].volumeRight = volumes[v - 1];
        SPU_VOICES[v].sampleRate = 0x1000;
        SPU_VOICES[v].sampleStartAddr = 0x1080 >> 3;
        SPU_VOICES[v].adsrLo = 0x00ff;
        SPU_VOICES[v].adsrHi = 0x1fc0;
    }
    const uint16_t mask = ((1 << voices) - 1) << 1;
    SPU_REVERB_EN_LOW = mask;
    SPU_KEY_ON_LOW = mask;
    lines(100);
    run(&c, gain, gain, wall ? 1 : 16);
    SPU_KEY_OFF_LOW = 0xffff;
    int worst = 0;
    int loud = 0;
    for (int side = 0; side < 2; side++) {
        const int16_t *tape = s_area + s_same[side];
        int best = STEPS;
        // Where the noise was, is anyone's guess.
        for (int start = 0; start < SAMPLES && best; start++) {
            int wrong = 0;
            int at = start;
            for (int n = 4; n < STEPS && wrong < best; n++) {
                const int value = finish(product(finish(filter(&s_input[at + 39])), (int16_t)gain) +
                                         product(s_area[s_sameSource[side] + n], wall));
                wrong += tape[n] != finish(product(value, 0x7fff));
                at += 2;
                if (at >= SAMPLES) at -= SAMPLES;
                if (n == 12 && wrong > 4) wrong = best;
            }
            if (wrong < best) best = wrong;
        }
        if (best > worst) worst = best;
        for (int n = 4; n < STEPS; n++) loud += tape[n] > 0x2000 || tape[n] < -0x2000;
    }
    ramsyscall_printf("OBS spu-reverb-core input %s: wrong %d loud %d\n", name, worst, loud);
    return loud > 50 ? worst : -1;
}
)

CESTER_TEST(presets, spu_reverb_core,
    static const struct Coefficients room = {0x6d80, {0x54b8, -0x4130, 0, 0}, -0x4580, 0x5800, 0x5300};
    static const struct Coefficients hall = {0x6000, {0x5000, 0x4c00, -0x4800, -0x4400}, -0x4000, 0x6000, 0x5c00};
    cester_assert_int_eq(0, stages("room", &room, 3));
    cester_assert_int_eq(0, stages("hall", &hall, 3));
    // Loud enough to clamp.
    cester_assert_int_eq(0, stages("hall, loud", &hall, 0));
)

CESTER_TEST(odd_coefficients, spu_reverb_core,
    static const struct Coefficients odd = {0x1235, {0x2467, -0x1655, 0x1cdf, -0x0edd}, 0x3457, 0x1679, -0x2843};
    static const struct Coefficients loud = {0x4001, {0x7ffb, 0x7ff3, -0x7ffb, -0x7fef}, 0x4003, 0x7ff1, -0x7ff9};
    static const struct Coefficients one = {0x7fff, {1, 1, 1, 1}, 1, 1, 1};
    cester_assert_int_eq(0, stages("odd", &odd, 2));
    cester_assert_int_eq(0, stages("large", &loud, 0));
    cester_assert_int_eq(0, stages("small", &one, 0));
)

// -8000h where a coefficient is negated or taken from 1.
CESTER_TEST(minus_one, spu_reverb_core,
    static const struct Coefficients first = {-0x8000, {-0x8000, 0, 0, 0}, -0x8000, -0x8000, 0};
    static const struct Coefficients second = {-0x7fff, {0, -0x8000, 0, 0}, 0x5555, 0, -0x8000};
    static const struct Coefficients all = {-0x8000, {-0x8000, -0x8000, -0x8000, -0x8000}, -0x8000, -0x8000, -0x8000};
    cester_assert_int_eq(0, stages("-1, first", &first, 2));
    cester_assert_int_eq(0, stages("-1, second", &second, 2));
    cester_assert_int_eq(0, stages("-1, all", &all, 0));
)

// Where a tap reads the very cell that the unit writes in the same step, the order counts.
CESTER_TEST(reads_and_writes_of_one_cell, spu_reverb_core,
    quiet();
    // The first comb tap is read before the second reflection is written, the second one after it. The reflections
    // write 0.
    cester_assert_int_eq(0xfff, sameCell(3, 12, s_diff, 0x7fff, s_apf1));
    cester_assert_int_eq(0, sameCell(4, 14, s_diff, 0x7fff, s_apf1));
    // The tap of the second all-pass is read before the first one is written: 1000h without it, half of that with it.
    cester_assert_int_eq(0x800, sameCell(9, -1, s_apf1, 0x4000, s_apf2));
)

// The voices are added up in full, and the sum is clamped before the filter.
CESTER_TEST(voices_into_the_input, spu_reverb_core,
    static const uint16_t full[4] = {0x3fff, 0x3fff, 0x3fff, 0x3fff};
    static const uint16_t opposed[3] = {0x3fff, 0x3fff, 0x4000};
    static const uint16_t odd[4] = {0x2801, 0x1402, 0x7204, 0x0108};
    cester_assert_int_eq(0, input("one", 1, full, 0x7fff, 0));
    cester_assert_int_eq(0, input("four", 4, full, 0x7fff, 0));
    cester_assert_int_eq(0, input("opposed", 3, opposed, 0x8000, 0));
    cester_assert_int_eq(0, input("odd volumes", 4, odd, 0x5a5b, 0));
    cester_assert_int_eq(0, input("with a reflection", 1, full, 0x5a5b, 0x3457));
)
