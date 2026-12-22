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

// The arithmetic of the voice ADPCM decoder, checked sample by sample through
// the voice 1 capture ring at pitch 1000h.
//
// Each case plays 16 blocks of pseudo random nibbles and compares the ring with
// the decoder written out below, followed by the four gaussian taps at index 0
// and the envelope. Any rounding difference in the filter feeds back and grows,
// so one wrong bit fails a case on hundreds of samples.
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

// The cases PCSX-Redux decodes differently, skipped when built for it.
#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "../spu-dma-write.h"

#define UPLOAD_ADDR 0x1080u
#define BLOCKS 18
#define SAMPLES (BLOCKS * 28)

// clang-format off

CESTER_BODY(
static uint8_t s_data[BLOCKS * 16 + 32] __attribute__((aligned(4)));
static int16_t s_capture[512] __attribute__((aligned(4)));
static int16_t s_decoded[SAMPLES];
static uint32_t s_random;

static uint8_t nextRandom(void) {
    s_random ^= s_random << 13;
    s_random ^= s_random >> 17;
    s_random ^= s_random << 5;
    return s_random >> 11;
}

static int clamp16(int v) { return v < -32768 ? -32768 : v > 32767 ? 32767 : v; }

// What the hardware computes. Each feedback term keeps one bit more than the
// result, the sum is halved, and the history holds the clamped sample. Filters
// 5 to 15 have no feedback. Shifts 13 to 15 leave -128 or 0.
static void decode(const uint8_t *data) {
    static const int8_t kFilters[5][2] = {{0, 0}, {60, 0}, {115, -52}, {98, -55}, {122, -60}};
    int old = 0;
    int older = 0;
    int out = 0;
    for (int b = 0; b < BLOCKS; b++, data += 16) {
        const int filter = data[0] >> 4;
        const int shift = data[0] & 15;
        const int f0 = filter < 5 ? kFilters[filter][0] : 0;
        const int f1 = filter < 5 ? kFilters[filter][1] : 0;
        for (int i = 0; i < 28; i++) {
            const int nibble = (data[2 + i / 2] >> ((i & 1) * 4)) & 15;
            const int16_t t = nibble << 12;
            const int s = shift < 13 ? t >> shift : t < 0 ? -128 : 0;
            const int v = clamp16(s + (((old * f0 >> 5) + (older * f1 >> 5)) >> 1));
            older = old;
            old = v;
            s_decoded[out++] = v;
        }
    }
}

static int expected(int n, int envelope) {
    const int s = (s_decoded[n - 3] * 0x12c7 >> 14) + (s_decoded[n - 2] * 0x59b3 >> 14) +
                  (s_decoded[n - 1] * 0x1307 >> 14) + (-s_decoded[n] >> 14);
    return (s >> 1) * envelope >> 15;
}

static void readRing(uint32_t addr, int16_t *dst) {
    const uint16_t tsa = addr >> 3;
    SPU_RAM_DTA = tsa;
    for (int i = 0; i < 0xF01 && SPU_RAM_DTA != tsa; i++);
    SPU_CTRL = (SPU_CTRL & ~0x0030) | 0x0030;
    for (int i = 0; i < 0xF01 && (SPU_STATUS & 0x0030) != 0x0030; i++);
    HW_U32(0x1f801014) = (HW_U32(0x1f801014) & 0xf0ffffff) | 0x22000000;
    DMA_CTRL[DMA_SPU].MADR = (uint32_t)dst & 0x1fffffff;
    DMA_CTRL[DMA_SPU].BCR = (8 << 16) | 0x10;
    DMA_CTRL[DMA_SPU].CHCR = 0x01000200;
    for (int i = 0; i < 0x100000 && (DMA_CTRL[DMA_SPU].CHCR & 0x01000000) != 0; i++);
    SPU_CTRL = SPU_CTRL & ~0x0030;
}

static int waitHalf(int half) {
    for (int i = 0; i < 4000000; i++) {
        if (((SPU_STATUS >> 11) & 1) == half) return 1;
    }
    return 0;
}

// Plays the 16 headers, each on a block of random nibbles, after a silent block.
// Returns how many samples of the capture differ from the decoder above, or -1
// when the capture did not run or the envelope is not where it should be.
static int play(const char *name, const uint8_t headers[16], uint32_t seed) {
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

    s_random = seed;
    for (int b = 0; b < BLOCKS; b++) {
        const int silent = b == 0 || b == BLOCKS - 1;
        s_data[b * 16] = silent ? 0x0c : headers[b - 1];
        s_data[b * 16 + 1] = b == BLOCKS - 1 ? 7 : 0;
        for (int i = 2; i < 16; i++) s_data[b * 16 + i] = silent ? 0 : nextRandom();
    }
    decode(s_data);
    spu_dma_write(UPLOAD_ADDR, s_data, sizeof(s_data));

    SPU_VOICES[1].sampleRate = 0x1000;
    SPU_VOICES[1].sampleStartAddr = UPLOAD_ADDR >> 3;
    SPU_VOICES[1].adsrLo = 0x00ff;
    SPU_VOICES[1].adsrHi = 0x1fc0;
    SPU_VOICES[1].volumeLeft = 0;
    SPU_VOICES[1].volumeRight = 0;
    // Key on at the start of the ring, then read each half while the other one
    // is being written.
    int ran = waitHalf(1) && waitHalf(0);
    SPU_KEY_ON_LOW = 1 << 1;
    ran = ran && waitHalf(1);
    const int envelope = SPU_VOICES[1].currentVolume;
    readRing(0x0800, &s_capture[0]);
    ran = ran && waitHalf(0);
    readRing(0x0a00, &s_capture[256]);
    SPU_KEY_OFF_LOW = 1 << 1;

    // The voice starts a few samples into the ring, how many depends on the boot.
    int best = SAMPLES;
    int bestLag = 0;
    for (int lag = 0; lag < 16; lag++) {
        int bad = 0;
        for (int n = 28; n < SAMPLES - 28 && n + lag < 512; n++) bad += s_capture[n + lag] != expected(n, envelope);
        if (bad < best) {
            best = bad;
            bestLag = lag;
        }
    }
    ramsyscall_printf("OBS spu-adpcm-decode %s envelope=%04x lag=%d mismatches=%d\n", name, envelope, bestLag, best);
    return ran && envelope == 0x7ff7 ? best : -1;
}
)

CESTER_TEST(shifts_without_filter, spu_adpcm_decode,
    static const uint8_t kHeaders[16] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                                         0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x02, 0x01, 0x00};
    const int bad = play("shifts", kHeaders, 0x01234567);
    cester_assert_int_eq(0, bad);
)

CESTER_MAYBE_TEST(filters_round_with_a_guard_bit, spu_adpcm_decode,
    static const uint8_t kHeaders[16] = {0x16, 0x16, 0x16, 0x16, 0x27, 0x27, 0x27, 0x27,
                                         0x37, 0x37, 0x37, 0x37, 0x48, 0x48, 0x48, 0x48};
    const int bad = play("filters", kHeaders, 0x12345678);
    cester_assert_int_eq(0, bad);
)

CESTER_MAYBE_TEST(history_holds_the_clamped_sample, spu_adpcm_decode,
    static const uint8_t kHeaders[16] = {0x11, 0x11, 0x11, 0x11, 0x22, 0x22, 0x22, 0x22,
                                         0x32, 0x32, 0x32, 0x32, 0x42, 0x42, 0x42, 0x42};
    const int bad = play("clamp", kHeaders, 0x23456789);
    cester_assert_int_eq(0, bad);
)

CESTER_MAYBE_TEST(filters_5_to_15_have_no_feedback, spu_adpcm_decode,
    static const uint8_t kHeaders[16] = {0x53, 0x63, 0x73, 0x83, 0x93, 0xa3, 0xb3, 0xc3,
                                         0xd3, 0xe3, 0xf3, 0x04, 0x54, 0xf4, 0x84, 0xc4};
    const int bad = play("reserved filters", kHeaders, 0x3456789a);
    cester_assert_int_eq(0, bad);
)

CESTER_MAYBE_TEST(shifts_13_to_15_leave_only_the_sign, spu_adpcm_decode,
    static const uint8_t kHeaders[16] = {0x0d, 0x0e, 0x0f, 0x0c, 0x1d, 0x1e, 0x1f, 0x2d,
                                         0x2e, 0x2f, 0x3d, 0x3e, 0x3f, 0x4d, 0x4e, 0x4f};
    const int bad = play("reserved shifts", kHeaders, 0x456789ab);
    cester_assert_int_eq(0, bad);
)
