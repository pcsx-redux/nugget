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

// In every sample the SPU goes through the voices one after the other, voice 0 first, 24 cycles each, and a
// voice takes its registers when its turn comes. So a write in the middle of that counts in this sample for the
// voices still to come, and in the next one for the others. SPUCNT bit 15 is looked at in every voice's turn too, bit 14
// once, after the last voice.
//
// One voice plays a level on the left, another one on the right, both into the reverb unit only, whose work area
// then holds the unit's input like a tape. A step from one level to another in the input is on the tape at
// 2 * sum(end - y) / (end - start) samples, however the unit's filter has spread it.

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
#include "../spu-test-util.h"

#define LEVEL 0x2000u
#define RAMP 0x2010u
#define TAPE_LEFT 0x7e000u
#define TAPE_RIGHT 0x7f000u
#define TAPE_LENGTH 512

// clang-format off

CESTER_BODY(
    enum Write { EON, VOLUME, ADSR, MUTE, PITCH, OFF };
    static int16_t s_tape[2][TAPE_LENGTH] __attribute__((aligned(4)));
    static uint16_t s_blocks[64] __attribute__((aligned(4)));
    static uint16_t now() { return (uint16_t)COUNTERS[2].value; }
    // In units of 8 cycles, 96 of them to a sample.
    static void until(uint16_t origin, unsigned ticks) { while ((uint16_t)(now() - origin) < ticks); }
    static void samples(unsigned n) { while (n--) until(now(), 96); }

    static void readTape(uint32_t from, int16_t *to) {
        SPU_CTRL = SPU_CTRL & ~0x30;
        samples(4);
        SPU_RAM_DTA = from >> 3;
        samples(2);
        SPU_CTRL = (SPU_CTRL & ~0x30) | 0x30;
        samples(4);
        HW_U32(0x1f801014) = (HW_U32(0x1f801014) & 0xf0ffffff) | 0x22000000;
        DMA_BARRIER();
        DMA_CTRL[DMA_SPU].MADR = (uint32_t)to & 0x1fffffff;
        DMA_CTRL[DMA_SPU].BCR = ((TAPE_LENGTH * 2 / 64) << 16) | 0x10;
        DMA_CTRL[DMA_SPU].CHCR = 0x01000200;
        for (int i = 0; (i < 0x100000) && (DMA_CTRL[DMA_SPU].CHCR & 0x01000000); i++);
        samples(4);
        SPU_CTRL = SPU_CTRL & ~0x30;
        samples(4);
        DMA_BARRIER();
    }

    // Where the step is, in samples, or -1 without one. The sum always comes out half way between two samples, or
    // 1/100 less where the divisions cut it off. Adding 25 before the last division takes both down to the same sample.
    static int place(const int16_t *written) {
        volatile const int16_t *tape = written;
        const int start = tape[28];
        const int end = tape[372];
        const int height = end - start;
        if ((height < 1000) && (height > -1000)) return -1;
        int sum = 0;
        for (int i = 32; i < 368; i++) sum += end - tape[i];
        return ((sum / height) * 200 + (sum % height) * 200 / height + 25) / 100;
    }

    // Writes `ticks` into a sample. For the voice on the left and the one on the right, the sample that has the
    // first of it, or with a pitch of 0 the level that is held.
    static void record(enum Write what, unsigned left, unsigned right, unsigned ticks, int result[2]) {
        const uint32_t both = (1 << left) | (1 << right);
        volatile uint16_t *l = (volatile uint16_t *)&SPU_VOICES[left];
        volatile uint16_t *r = (volatile uint16_t *)&SPU_VOICES[right];
        for (int i = 0; i < 24; i++) SPU_VOICES[i].volumeLeft = SPU_VOICES[i].volumeRight = 0;
        SPU_REVERB_EN_LOW = what == EON ? 0 : both;
        SPU_REVERB_EN_HIGH = what == EON ? 0 : both >> 16;
        SPU_VOICES[left].sampleStartAddr = SPU_VOICES[right].sampleStartAddr = (what == PITCH ? RAMP : LEVEL) >> 3;
        SPU_VOICES[left].sampleRate = SPU_VOICES[right].sampleRate = what == PITCH ? 0x0400 : 0x1000;
        SPU_VOICES[left].adsrLo = SPU_VOICES[right].adsrLo = 0x000f;
        SPU_VOICES[left].adsrHi = SPU_VOICES[right].adsrHi = 0x1fc0;
        if (what != VOLUME) {
            SPU_VOICES[left].volumeLeft = 0x3fff;
            SPU_VOICES[right].volumeRight = 0x3fff;
        }
        SPU_CTRL = 0xc080;
        if (what != PITCH) {
            SPU_KEY_ON_LOW = both;
            SPU_KEY_ON_HIGH = both >> 16;
        }
        samples(100);
        const uint16_t start = edge();
        until(start, 96 * 4 + 48);
        SPU_REVERB_ADDR = 0xfc00;
        until(start, 96 * 10 + 48);
        if (what == PITCH) {
            SPU_KEY_ON_LOW = both;
            SPU_KEY_ON_HIGH = both >> 16;
        }
        until(start, 96 * 300 + ticks);
        switch (what) {
            case EON:
                SPU_REVERB_EN_LOW = both;
                SPU_REVERB_EN_HIGH = both >> 16;
                break;
            case VOLUME: l[0] = 0x3fff; r[1] = 0x3fff; break;
            case ADSR: l[5] = 0x4000; r[5] = 0x4000; break;
            case MUTE: SPU_CTRL = 0x8080; break;
            case OFF: SPU_CTRL = 0x4080; break;
            case PITCH: l[2] = 0; r[2] = 0; break;
        }
        // Two waits: a single one for 680 samples is so close to a turn of the counter that it can miss its end.
        until(start, 96 * 400);
        samples(480);
        SPU_CTRL = 0xc000;
        samples(8);
        readTape(TAPE_LEFT, s_tape[0]);
        readTape(TAPE_RIGHT, s_tape[1]);
        for (int side = 0; side < 2; side++) {
            volatile const int16_t *tape = s_tape[side];
            result[side] = what == PITCH ? tape[370] : place(s_tape[side]);
        }
        SPU_KEY_OFF_LOW = both;
        SPU_KEY_OFF_HIGH = both >> 16;
        samples(8);
    }

    // At 72 ticks all voices have had their turn, and the bit has been looked at. Between there and the same
    // place a sample later, the tick from which on a write counts a sample later, for both sides. -1 for a side
    // where the first write is not heard, or the last one is heard in the same sample as the first.
    static void turns(enum Write what, unsigned left, unsigned right, int result[2]) {
        int first[2];
        int last[2];
        record(what, left, right, 74, first);
        record(what, left, right, 74 + 96, last);
        for (int side = 0; side < 2; side++) {
            if ((last[side] == first[side]) || ((what != PITCH) && ((first[side] < 0) || (last[side] < 0)))) {
                result[side] = -1;
                continue;
            }
            int low = 74;
            int high = 74 + 96;
            while (high - low > 1) {
                int here[2];
                const int middle = (low + high) / 2;
                record(what, left, right, middle, here);
                if (here[side] == first[side]) {
                    low = middle;
                } else {
                    high = middle;
                }
            }
            result[side] = high;
        }
    }

    // The voices' turns against that of voice 0, 3 ticks each.
    static int inOrder(enum Write what) {
        static const uint8_t pairs[3][2] = {{0, 1}, {5, 12}, {16, 23}};
        int zero = 0;
        int good = 1;
        for (int i = 0; i < 3; i++) {
            int at[2];
            turns(what, pairs[i][0], pairs[i][1], at);
            if (i == 0) zero = at[0];
            ramsyscall_printf("voice %d at %d, voice %d at %d\n", pairs[i][0], at[0], pairs[i][1], at[1]);
            for (int side = 0; side < 2; side++) {
                const int off = at[side] - zero - 3 * pairs[i][side];
                if ((at[side] < 0) || (off < -4) || (off > 4)) good = 0;
            }
        }
        // Soon after the start of a sample, which edge() sees a little late.
        if ((zero < 84) || (zero > 98) || s_timeouts) good = 0;
        return good;
    }
)

CESTER_BEFORE_ALL(voice_turns_tests,
    // An interrupt handler would hold up what is timed here.
    IMASK = 0;
    COUNTERS[2].mode = 0x0200;
    DPCR |= 0x000b0000;
    SPU_CTRL = 0xc000;
    // The unit writes at the old address until it gets a new one, so it has this one before bit 7 is ever set.
    spu_park_reverb();
    SPU_REVERB_ADDR = 0xfc00;
    SPU_VOL_MAIN_LEFT = 0;
    SPU_VOL_MAIN_RIGHT = 0;
    SPU_REVERB_LEFT = 0;
    SPU_REVERB_RIGHT = 0;
    SPU_PITCH_MOD_LOW = 0;
    SPU_PITCH_MOD_HIGH = 0;
    SPU_NOISE_EN_LOW = 0;
    SPU_NOISE_EN_HIGH = 0;
    SPU_RAM_DTC = 4;
    for (int i = 0; i < 24; i++) SPU_VOICES[i].adsrHi = 0;
    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xffff;
    samples(100);
    // A block of one level, and four with a slow saw.
    for (int i = 0; i < 64; i++) s_blocks[i] = 0;
    s_blocks[0] = 0x0700;
    for (int i = 1; i < 8; i++) s_blocks[i] = 0x7777;
    for (int b = 0; b < 4; b++) {
        s_blocks[8 + b * 8] = b == 0 ? 0x0400 : b == 3 ? 0x0300 : 0;
        for (int n = 0; n < 28; n++) {
            const int value = n < 14 ? n - 7 : 20 - n;
            s_blocks[9 + b * 8 + n / 4] |= (value & 15) << (4 * (n % 4));
        }
    }
    spu_dma_write(LEVEL, s_blocks, sizeof(s_blocks));
    volatile uint16_t *reverb = (volatile uint16_t *)SPU_REVERB;
    // The input goes to the two tapes and nowhere else that is not written again later.
    reverb[2] = 0x7fff;
    reverb[11] = (TAPE_RIGHT - TAPE_LEFT) >> 3;
    reverb[18] = reverb[19] = 1;
    reverb[26] = reverb[27] = reverb[28] = reverb[29] = 1;
    reverb[30] = reverb[31] = 0x7fff;
)

CESTER_BEFORE_EACH(voice_turns_tests, testname, testindex,
    s_timeouts = 0;
)

CESTER_TEST(reverbSendOneVoiceAfterTheOther, voice_turns_tests,
    cester_assert_true(inOrder(EON));
)

CESTER_TEST(volumeOneVoiceAfterTheOther, voice_turns_tests,
    cester_assert_true(inOrder(VOLUME));
)

CESTER_TEST(adsrOneVoiceAfterTheOther, voice_turns_tests,
    cester_assert_true(inOrder(ADSR));
)

CESTER_TEST(pitchOneVoiceAfterTheOther, voice_turns_tests,
    cester_assert_true(inOrder(PITCH));
)

// All voices at once, 72 ticks after voice 0 has had its turn.
CESTER_TEST(muteAfterTheLastVoice, voice_turns_tests,
    int at[2];
    int voices[2];
    turns(MUTE, 0, 23, at);
    turns(EON, 0, 23, voices);
    ramsyscall_printf("mute at %d and %d, voices 0 and 23 at %d and %d\n", at[0], at[1], voices[0], voices[1]);
    cester_assert_int_eq(0, s_timeouts);
    cester_assert_int_ge(at[0], 0);
    cester_assert_int_ge(at[1], 0);
    cester_assert_int_ge(voices[0], 0);
    cester_assert_int_ge(voices[1], 0);
    cester_assert_int_ge(at[0], voices[0] + 68);
    cester_assert_int_le(at[0], voices[0] + 78);
    cester_assert_int_ge(at[1], voices[0] + 68);
    cester_assert_int_le(at[1], voices[0] + 78);
)

// Written at the same moment, a volume and an ADSR rate are heard one sample later than the reverb send.
CESTER_TEST(levelsAreHeardASampleLater, voice_turns_tests,
    int send[2];
    int volume[2];
    int adsr[2];
    record(EON, 1, 12, 78, send);
    record(VOLUME, 1, 12, 78, volume);
    record(ADSR, 1, 12, 78, adsr);
    ramsyscall_printf("send %d %d, volume %d %d, adsr %d %d\n", send[0], send[1], volume[0], volume[1], adsr[0], adsr[1]);
    cester_assert_int_eq(0, s_timeouts);
    cester_assert_int_ge(send[0], 0);
    cester_assert_int_ge(send[1], 0);
    cester_assert_int_eq(volume[0], send[0] + 1);
    cester_assert_int_eq(volume[1], send[1] + 1);
    cester_assert_int_eq(adsr[0], send[0] + 1);
    cester_assert_int_eq(adsr[1], send[1] + 1);
)

// SPUCNT bit 15 at 0 stops a voice when its turn comes.
CESTER_TEST(theSpuGoesOffOneVoiceAfterTheOther, voice_turns_tests,
    cester_assert_true(inOrder(OFF));
)

// A key-on from while the SPU is off is heard if bit 15 is back by the voice's turn, in the second or third sample after it.
CESTER_TEST(keyOnWhileOffUntilTheTurn, voice_turns_tests,
    static const uint8_t voices[3] = {0, 12, 23};
    int at[3];
    for (int i = 0; i < 3; i++) {
        const uint32_t bit = 1 << voices[i];
        SPU_VOICES[voices[i]].sampleStartAddr = LEVEL >> 3;
        SPU_VOICES[voices[i]].sampleRate = 0x1000;
        SPU_VOICES[voices[i]].adsrLo = 0x000f;
        SPU_VOICES[voices[i]].adsrHi = 0x1fc0;
        int low = 0;
        int high = 96 * 4;
        while (high - low > 1) {
            const int middle = (low + high) / 2;
            const uint16_t start = edge();
            until(start, 96 * 10);
            SPU_CTRL = 0x4000;
            until(start, 96 * 20 + 48);
            SPU_KEY_ON_LOW = bit;
            SPU_KEY_ON_HIGH = bit >> 16;
            until(start, 96 * 20 + 60 + middle);
            SPU_CTRL = 0xc000;
            until(start, 96 * 60);
            if (SPU_VOICES[voices[i]].currentVolume != 0) {
                low = middle;
            } else {
                high = middle;
            }
        }
        at[i] = high + 60;
    }
    ramsyscall_printf("voices 0, 12 and 23 until %d, %d and %d\n", at[0], at[1], at[2]);
    // Key-ons are looked at in every other sample, which one of the two is not the same in every run.
    const int late = at[0] >= 232 ? 96 : 0;
    cester_assert_int_eq(0, s_timeouts);
    cester_assert_int_ge(at[0], late + 180);
    cester_assert_int_le(at[0], late + 194);
    cester_assert_int_ge(at[1], at[0] + 36 - 5);
    cester_assert_int_le(at[1], at[0] + 36 + 5);
    cester_assert_int_ge(at[2], at[0] + 69 - 5);
    cester_assert_int_le(at[2], at[0] + 69 + 5);
)

// The current volume has a fixed level from the voice's turn on, or for main volume from after the reverb unit.
CESTER_TEST(currentVolumeFollowsAtTheTurn, voice_turns_tests,
    static const uint8_t voices[3] = {0, 1, 23};
    int at[4];
    for (int i = 0; i < 4; i++) {
        volatile uint16_t *volume = i == 3 ? &SPU_VOL_MAIN_LEFT : (volatile uint16_t *)&SPU_VOICES[voices[i]];
        volatile uint16_t *current = (volatile uint16_t *)(i == 3 ? 0x1f801db8 : 0x1f801e00 + voices[i] * 4);
        int low = 20;
        int high = 20 + 110;
        while (high - low > 1) {
            const int middle = (low + high) / 2;
            *volume = 0;
            const uint16_t start = edge();
            until(start, 96 * 10 + 20);
            *volume = 0x1234;
            until(start, 96 * 10 + middle);
            if (*current != 0) {
                high = middle;
            } else {
                low = middle;
            }
        }
        *volume = 0;
        at[i] = high;
    }
    ramsyscall_printf("voices 0, 1 and 23 at %d, %d and %d, main volume at %d\n", at[0], at[1], at[2], at[3]);
    cester_assert_int_eq(0, s_timeouts);
    cester_assert_int_ge(at[0], 86);
    cester_assert_int_le(at[0], 102);
    cester_assert_int_ge(at[1], at[0] - 2);
    cester_assert_int_le(at[1], at[0] + 8);
    cester_assert_int_ge(at[2], at[0] - 27 - 5);
    cester_assert_int_le(at[2], at[0] - 27 + 5);
    cester_assert_int_ge(at[3], at[2] + 14);
    cester_assert_int_le(at[3], at[2] + 30);
)

// So a sweep written right after a fixed level goes on from the level before, unless the turn is between the two.
CESTER_TEST(sweepGoesOnFromTheLevelBefore, voice_turns_tests,
    int before = 0;
    int written = 0;
    for (int i = 0; i < 24; i++) {
        volatile uint16_t *volume = i & 1 ? &SPU_VOL_MAIN_LEFT : &SPU_VOICES[12].volumeLeft;
        volatile uint16_t *current = (volatile uint16_t *)(i & 1 ? 0x1f801db8 : 0x1f801e30);
        for (int apart = 0; apart < 2; apart++) {
            *volume = 0x1000;
            const uint16_t start = edge();
            until(start, 96 * 10 + i * 4);
            *volume = 0;
            if (apart) until(start, 96 * 11 + i * 4 + 8);
            // Up by 7 in every sample.
            *volume = 0x802c;
            until(start, 96 * 20 + 48);
            const unsigned level = *current;
            if (!apart && (level > 0x2000) && (level < 0x2100)) before++;
            if (apart && (level < 0x100)) written++;
        }
        *volume = 0;
    }
    ramsyscall_printf("%d of 24 from the level before, %d of 24 from 0 a sample later\n", before, written);
    cester_assert_int_eq(0, s_timeouts);
    cester_assert_int_ge(before, 21);
    cester_assert_int_eq(written, 24);
)
