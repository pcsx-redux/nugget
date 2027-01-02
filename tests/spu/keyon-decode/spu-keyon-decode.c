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

// What a voice plays right after key-on, read from the voice 1 capture ring.
//
// The readout has a lead of two samples on the envelope: the interpolation
// window is loaded with samples 0 to 3, the pitch counter advances twice in
// silence, and only then does the attack take its first step.
//
// The ADPCM filter history is not cleared. The voice decodes 12 samples at a
// time, counted from its key-on, and the next key-on finds the last two samples
// of such a group.
//
// These 12 are also the size of the ring that the voice decodes into. A key-on sets
// the voice's place in it back to the beginning, but not while SPUCNT bit 15 is 0.
// Then the note is ahead or behind, and the next key-on may find a group earlier or
// later (SCPH-1000, 1001, 5501, 7001).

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

#define OLD_ADDR 0x4000u
#define OLD_BLOCKS 28
#define NEW_ADDR 0x1080u
#define NEW_BLOCKS 4
#define COMPARED 12

// clang-format off

CESTER_BODY(
static uint8_t s_oldData[OLD_BLOCKS * 16] __attribute__((aligned(4)));
static uint8_t s_newData[NEW_BLOCKS * 16] __attribute__((aligned(4)));
static int16_t s_old[OLD_BLOCKS * 28];
static int16_t s_new[NEW_BLOCKS * 28];
static int16_t s_capture[256] __attribute__((aligned(4)));
static uint32_t s_random;
static int s_silent;  // first silent sample of the ring
static int s_onset;   // first sample of the new note

static uint8_t nextRandom(void) { return spu_random(&s_random) >> 11; }

static void reset(void) {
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
    s_random = 0x13572468;
}

// The old note: a block of filter 0, then filters 1 to 3 in turn, all random. It
// lasts 784 samples and no test plays it longer than that.
static void uploadOld(void) {
    for (int b = 0; b < OLD_BLOCKS; b++) {
        uint8_t *block = &s_oldData[b * 16];
        block[0] = b == 0 ? 0x04 : 0x14 + ((b % 3) << 4);
        block[1] = b == 0 ? 4 : b == OLD_BLOCKS - 1 ? 3 : 0;
        for (int i = 2; i < 16; i++) block[i] = nextRandom();
    }
    spu_adpcm_decode(s_oldData, OLD_BLOCKS, 0, 0, s_old);
    spu_dma_write(OLD_ADDR, s_oldData, sizeof(s_oldData));
}

// An old note of two blocks without a loop. The voice goes silent after them and
// reads on from the repeat address, which gets three more blocks that loop.
#define ONESHOT_BLOCKS 2
#define REPEAT_BLOCKS 3
static void uploadOneShot(void) {
    for (int b = 0; b < OLD_BLOCKS; b++) {
        uint8_t *block = &s_oldData[b * 16];
        if (b >= ONESHOT_BLOCKS + REPEAT_BLOCKS) {
            for (int i = 0; i < 16; i++) block[i] = block[i - REPEAT_BLOCKS * 16];
            continue;
        }
        block[0] = b == 0 ? 0x04 : 0x14 + ((b % 3) << 4);
        block[1] = b == ONESHOT_BLOCKS - 1 ? 1 : b == ONESHOT_BLOCKS + REPEAT_BLOCKS - 1 ? 3 : 0;
        for (int i = 2; i < 16; i++) block[i] = nextRandom();
    }
    spu_adpcm_decode(s_oldData, OLD_BLOCKS, 0, 0, s_old);
    spu_dma_write(OLD_ADDR, s_oldData, sizeof(s_oldData));
}

static void uploadNew(uint8_t header, int silent) {
    for (int b = 0; b < NEW_BLOCKS; b++) {
        uint8_t *block = &s_newData[b * 16];
        block[0] = header;
        block[1] = b == 0 ? 4 : b == NEW_BLOCKS - 1 ? 3 : 0;
        for (int i = 2; i < 16; i++) block[i] = silent ? 0 : nextRandom();
    }
    spu_dma_write(NEW_ADDR, s_newData, sizeof(s_newData));
}

static void setVoice(uint32_t addr, uint16_t pitch) {
    SPU_VOICES[1].sampleRate = pitch;
    SPU_VOICES[1].sampleStartAddr = addr >> 3;
    SPU_VOICES[1].adsrLo = 0x00ff;
    SPU_VOICES[1].adsrHi = 0x1fc0;
    SPU_VOICES[1].volumeLeft = 0;
    SPU_VOICES[1].volumeRight = 0;
}

// Plays the old note for about one lap of the ring, less `delay`, keys the new one
// on a few samples into the next lap and captures it. Returns 0 if it did not run.
static int play(uint16_t pitch, int delay) {
    SPU_KEY_OFF_LOW = 0xffff;
    for (volatile int i = 0; i < 100000; i++);
    setVoice(OLD_ADDR, 0x1000);
    SPU_VOICES[1].sampleRepeatAddr = (OLD_ADDR + ONESHOT_BLOCKS * 16) >> 3;
    SPU_KEY_OFF_LOW = 0;
    int ran = spu_wait_half(1) && spu_wait_half(0);
    for (volatile int i = 0; i < delay; i++);
    SPU_KEY_ON_LOW = 1 << 1;
    ran = ran && spu_wait_half(1) && spu_wait_half(0);
    setVoice(NEW_ADDR, pitch);
    for (volatile int i = 0; i < 300; i++);
    SPU_KEY_ON_LOW = 1 << 1;
    ran = ran && spu_wait_half(1);
    spu_read_ring(0x0800, s_capture);
    SPU_KEY_OFF_LOW = 1 << 1;

    s_silent = 2;
    while (s_silent < 64 && (s_capture[s_silent] != 0 || s_capture[s_silent + 1] != 0)) s_silent++;
    s_onset = s_silent;
    while (s_onset < 96 && s_capture[s_onset] == 0) s_onset++;
    return ran && s_silent < 64 && s_onset < 96;
}

// Compares the start of the note with s_new, whose pitch has no fraction.
static int mismatches(int step) {
    int bad = 0;
    for (int n = 0; n < COMPARED; n++) {
        const int envelope = n == 0 ? 0x3800 : n == 1 ? 0x7000 : 0x7fff;
        const int v = spu_gauss0(&s_new[3 + (n + 2) * step]) * envelope >> 15;
        // The first decay step, 7FFFh to 7FF7h, comes at any time.
        const int slack = n < 2 ? 0 : 8;
        const int d = s_capture[s_onset + n] - v;
        bad += d < -slack || d > slack;
    }
    return bad;
}

// The sample of the old note that was the newest one in its last audible output.
static int lastPlayed(void) {
    int found = -1;
    for (int k = 4; k < OLD_BLOCKS * 28; k++) {
        const int d0 = (spu_gauss0(&s_old[k]) * 0x7ff7 >> 15) - s_capture[s_silent - 1];
        const int d1 = (spu_gauss0(&s_old[k - 1]) * 0x7ff7 >> 15) - s_capture[s_silent - 2];
        if (d0 < -1 || d0 > 1 || d1 < -1 || d1 > 1) continue;
        if (found >= 0) return -1;
        found = k;
    }
    return found;
}

// Three notes: the old one, the same again from a key-on with SPUCNT bit 15 at 0 or at 1, and the new one. The
// second one is silent, because the bit is 0 for a while after its key-on as well. `delay` is for the key-on of the
// first, `wait` for the third. Returns 0 if it did not run.
static int playThree(int off, int delay, int wait) {
    SPU_KEY_OFF_LOW = 0xffff;
    for (volatile int i = 0; i < 100000; i++);
    setVoice(OLD_ADDR, 0x1000);
    SPU_KEY_OFF_LOW = 0;
    int ran = spu_wait_half(1) && spu_wait_half(0);
    for (volatile int i = 0; i < delay; i++);
    SPU_KEY_ON_LOW = 1 << 1;
    ran = ran && spu_wait_half(1);
    SPU_CTRL = 0x4000;
    for (volatile int i = 0; i < 1000; i++);
    if (!off) SPU_CTRL = 0xc000;
    for (volatile int i = 0; i < 1000; i++);
    SPU_KEY_ON_LOW = 1 << 1;
    for (volatile int i = 0; i < 1000; i++);
    SPU_CTRL = 0x4000;
    for (volatile int i = 0; i < 1000; i++);
    SPU_CTRL = 0xc000;
    ran = ran && spu_wait_half(0);
    setVoice(NEW_ADDR, 0x1000);
    for (volatile int i = 0; i < wait; i++);
    SPU_KEY_ON_LOW = 1 << 1;
    ran = ran && spu_wait_half(1);
    spu_read_ring(0x0800, s_capture);
    SPU_KEY_OFF_LOW = 1 << 1;
    s_onset = 0;
    while (s_onset < 96 && s_capture[s_onset] == 0) s_onset++;
    return ran && s_onset > 0 && s_onset < 96;
}

// Where the second note was when the third began, or -1 if that is not clear.
static int findHistory(void) {
    int found = -1;
    for (int k = 1; k < OLD_BLOCKS * 28; k++) {
        spu_adpcm_decode(s_newData, 1, s_old[k], s_old[k - 1], s_new);
        if (mismatches(1) != 0) continue;
        if (found >= 0) return -1;
        found = k;
    }
    return found;
}
)

CESTER_TEST(readout_leads_the_envelope_by_two_samples, spu_keyon_decode,
    reset();
    uploadOld();
    uploadNew(0x02, 0);
    spu_adpcm_decode(s_newData, NEW_BLOCKS, 0, 0, s_new);
    for (int step = 1; step < 4; step++) {
        const int ran = play(step << 12, 0);
        const int bad = mismatches(step);
        ramsyscall_printf("OBS spu-keyon-decode lead step=%d silent=%d onset=%d mismatches=%d\n", step, s_silent,
                          s_onset, bad);
        cester_assert_int_ne(0, ran);
        cester_assert_int_eq(0, bad);
    }
)

CESTER_TEST(history_is_the_end_of_a_12_sample_group, spu_keyon_decode,
    reset();
    uploadOld();
    uploadNew(0x4c, 1);
    uint32_t phases = 0;
    for (int rep = 0; rep < 24; rep++) {
        const int ran = play(0x1000, rep * 37);
        const int last = lastPlayed();
        const int group = (last + 9) / 12 * 12 - 1;
        int bad = -1;
        if (last >= 0 && group + 1 < OLD_BLOCKS * 28) {
            spu_adpcm_decode(s_newData, NEW_BLOCKS, s_old[group], s_old[group - 1], s_new);
            bad = mismatches(1);
            phases |= 1u << (last % 12);
        }
        ramsyscall_printf("OBS spu-keyon-decode history last=%d group=%d mismatches=%d\n", last, group, bad);
        cester_assert_int_ne(0, ran);
        cester_assert_int_eq(0, bad);
    }
    // A key-on is serviced every second sample, so half of the 12 positions are the most to expect.
    int seen = 0;
    for (int i = 0; i < 12; i++) seen += (phases >> i) & 1;
    cester_assert_int_ge(seen, 5);
)

// The same after a note that ended by itself. The voice is silent by then, so the
// history tells where it was. The loop is 84 samples long, a multiple of 12, so all
// the places in the stream that explain the capture have the same place in a group.
CESTER_TEST(history_runs_on_from_the_repeat_address, spu_keyon_decode,
    reset();
    uploadOneShot();
    uploadNew(0x4c, 1);
    for (int rep = 0; rep < 12; rep++) {
        const int ran = play(0x1000, rep * 37);
        int found = -1;
        int count = 0;
        int grouped = 0;
        for (int k = 1; k < OLD_BLOCKS * 28; k++) {
            spu_adpcm_decode(s_newData, 1, s_old[k], s_old[k - 1], s_new);
            if (mismatches(1) != 0) continue;
            found = k;
            count++;
            grouped += k % 12 == 11;
        }
        ramsyscall_printf("OBS spu-keyon-decode one-shot silent=%d onset=%d end=%d matches=%d grouped=%d\n", s_silent,
                          s_onset, found, count, grouped);
        cester_assert_int_ne(0, ran);
        cester_assert_int_ne(0, count);
        cester_assert_int_eq(count, grouped);
        // Well past the end of the note.
        cester_assert_int_ge(found, 300);
    }
)

// The first note is at another place in the ring each time. That makes a difference with the bit at 0 only.
CESTER_TEST(a_key_on_while_off_keeps_the_place_in_the_ring, spu_keyon_decode,
    reset();
    uploadOld();
    uploadNew(0x4c, 1);
    int moved = 0;
    for (int wait = 300; wait < 900; wait += 150) {
        int usual = 0;
        for (int rep = 0; rep < 15; rep++) {
            const int off = rep >= 3;
            const int ran = playThree(off, rep * 55, wait);
            const int found = findHistory();
            ramsyscall_printf("OBS spu-keyon-decode wait=%d off=%d onset=%d found=%d\n", wait, off, s_onset, found);
            cester_assert_int_ne(0, ran);
            cester_assert_int_eq(11, found % 12);
            if (rep == 0) usual = found;
            const int by = found - usual;
            cester_assert_int_ne(0, by == 0 || (off && (by == 12 || by == -12)));
            moved += by != 0;
        }
    }
    // 12 to 14 of the 48 on the consoles.
    cester_assert_int_ge(moved, 6);
)
