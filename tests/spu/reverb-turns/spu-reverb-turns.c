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

// The reverb unit runs right after the last voice, the left side in one sample and the right side in the next. It
// does not take its registers together: it reads each one when it gets to use it, over a bit more than 100 cycles.
// So a register written in the middle of that counts for this sample or for the next one, by the register.
//
// The work area holds a constant level, and one register is written at a chosen moment, so that something else is
// stored from then on. The first cell with the new value says whether the write came in time.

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
#include "tests/spu/spu-test-util.h"

#define REGION 64
#define AREA (40 * REGION)
#define BASE 0x60000u
// In ticks of 8 cycles.
#define SAMPLE 96
// Address registers count 8 bytes.
#define AT(region) ((region) * (REGION / 4))
// Two regions to read from, with different levels, and one with zeros.
#define READ1 8
#define READ2 12
#define ZEROS 16

// clang-format off

CESTER_BODY(
    enum Register {
        dAPF1, dAPF2, vIIR, vCOMB1, vCOMB2, vCOMB3, vCOMB4, vWALL, vAPF1, vAPF2,
        mLSAME, mRSAME, mLCOMB1, mRCOMB1, mLCOMB2, mRCOMB2, dLSAME, dRSAME, mLDIFF, mRDIFF,
        mLCOMB3, mRCOMB3, mLCOMB4, mRCOMB4, dLDIFF, dRDIFF, mLAPF1, mRAPF1, mLAPF2, mRAPF2,
        vLIN, vRIN, mBASE
    };
    // The place where the unit stores, in the order of the regions.
    enum Store { LSAME, RSAME, LDIFF, RDIFF, LAPF1, RAPF1, LAPF2, RAPF2 };
    struct Case {
        const char *name;
        uint8_t reg;
        uint8_t store;
        uint16_t before;
        uint16_t after;
        uint16_t level;
        // A store address: look where it points to after the write.
        uint8_t moved;
        // Ticks after the read of dLSAME.
        uint8_t place;
    };
    static int16_t s_area[AREA] __attribute__((aligned(4)));
    static uint8_t s_block[64] __attribute__((aligned(4)));
    static uint32_t s_edge;
    static uint32_t s_time;
    // The counter wraps every 15 ms, so it has to be looked at more often than that.
    static uint32_t now() {
        s_time += (uint16_t)(COUNTERS[2].value - (uint16_t)s_time);
        return s_time;
    }
    static void until(uint32_t t) { while ((int32_t)(now() - t) < 0); }
    static void samples(unsigned n) { until(now() + n * SAMPLE); }

    static void dma(uint32_t address, void *data, uint32_t bytes, int read) {
        const uint16_t mode = read ? 0x30 : 0x20;
        SPU_RAM_DTA = address >> 3;
        samples(2);
        SPU_CTRL = (SPU_CTRL & ~0x30) | mode;
        samples(4);
        HW_U32(0x1f801014) = (HW_U32(0x1f801014) & 0xf0ffffff) | (read ? 0x22000000 : 0x20000000);
        DMA_BARRIER();
        DMA_CTRL[DMA_SPU].MADR = (uint32_t)data & 0x1fffffff;
        DMA_CTRL[DMA_SPU].BCR = ((bytes >> 6) << 16) | 0x10;
        DMA_CTRL[DMA_SPU].CHCR = read ? 0x01000200 : 0x01000201;
        for (int i = 0; (i < 0x100000) && (DMA_CTRL[DMA_SPU].CHCR & 0x01000000); i++) now();
        samples(18);
        SPU_CTRL = SPU_CTRL & ~0x30;
        samples(6);
        DMA_BARRIER();
    }

    // The first cell of a store that is different when the register is written at this tick, -1 without one.
    static int firstChanged(const struct Case *c, int tick) {
        static const uint8_t reads[] = {mLCOMB1, mRCOMB1, mLCOMB2, mRCOMB2, dLSAME, dRSAME,
                                        mLCOMB3, mRCOMB3, mLCOMB4, mRCOMB4, dLDIFF, dRDIFF};
        volatile uint16_t *reverb = (volatile uint16_t *)SPU_REVERB;
        const int reg = c->reg;
        for (int i = 0; i < AREA; i++) {
            const int region = i / REGION;
            s_area[i] = (region < READ1) || (region >= 28) ? c->level
                        : region < READ2                   ? 0x2000
                        : region < ZEROS                   ? 0x4000
                                                           : 0;
        }
        SPU_CTRL = 0xc000;
        dma(BASE, s_area, sizeof(s_area), 0);
        for (int i = 0; i < 32; i++) reverb[i] = 0;
        reverb[dAPF1] = AT(28 - ZEROS);
        reverb[dAPF2] = AT(30 - ZEROS);
        reverb[vIIR] = 0x7fff;
        reverb[mLSAME] = AT(0);
        reverb[mRSAME] = AT(1);
        reverb[mLDIFF] = AT(2);
        reverb[mRDIFF] = AT(3);
        reverb[mLAPF1] = AT(28);
        reverb[mRAPF1] = AT(29);
        reverb[mLAPF2] = AT(30);
        reverb[mRAPF2] = AT(31);
        for (unsigned i = 0; i < sizeof(reads); i++) reverb[reads[i]] = AT(READ1);
        // What has to be on for the register to be heard.
        switch (reg) {
            case dLSAME: case dRSAME: case dLDIFF: case dRDIFF: reverb[vWALL] = 0x7fff; break;
            case mLCOMB1: case mRCOMB1: reverb[vCOMB1] = 0x7fff; break;
            case mLCOMB2: case mRCOMB2: reverb[vCOMB2] = 0x7fff; break;
            case mLCOMB3: case mRCOMB3: reverb[vCOMB3] = 0x7fff; break;
            case mLCOMB4: case mRCOMB4: reverb[vCOMB4] = 0x7fff; break;
            case dAPF1: reverb[vAPF1] = 0x8000; break;
            case dAPF2: reverb[vAPF2] = 0x8000; break;
            case vAPF1: reverb[dAPF1] = AT(28 - READ1); break;
            case vAPF2: reverb[dAPF2] = AT(30 - READ1); break;
        }
        volatile uint16_t *target = reg == mBASE ? &SPU_REVERB_ADDR : &reverb[reg];
        const uint16_t after = reg == mBASE ? (BASE >> 3) + AT(4) : c->after;
        if (reg != mBASE) *target = c->before;
        const uint32_t start = (now() / (2 * SAMPLE) + 4) * (2 * SAMPLE) + s_edge;
        until(start + SAMPLE / 2);
        SPU_REVERB_ADDR = BASE >> 3;
        until(start + 2 * SAMPLE + SAMPLE / 2);
        SPU_CTRL = 0xc080;
        until(start + 6 * SAMPLE + SAMPLE / 2);
        SPU_REVERB_ADDR = BASE >> 3;
        until(start + 20 * SAMPLE + tick);
        *target = after;
        until(start + 40 * SAMPLE + SAMPLE / 2);
        SPU_CTRL = 0xc000;
        dma(BASE, s_area, sizeof(s_area), 1);
        const int region = (c->store < LAPF1 ? c->store : 24 + c->store) + (c->moved ? 4 : 0);
        volatile const int16_t *cells = s_area + region * REGION;
        for (int i = 0; i < REGION; i++) {
            const int off = cells[i] - (int16_t)c->level;
            if ((off >= 0x200) || (off <= -0x200)) return i;
        }
        return -1;
    }

    // The tick between the two from which on a write is a sample pair late, -1 without one.
    static int place(const struct Case *c, int low, int high) {
        const int first = firstChanged(c, low);
        if ((first < 0) || (firstChanged(c, high) == first)) return -1;
        while (high - low > 1) {
            const int middle = (low + high) / 2;
            if (firstChanged(c, middle) == first) {
                low = middle;
            } else {
                high = middle;
            }
        }
        return high;
    }

    // The middle one of three tries: a write that is held up on the bus sends one astray now and then.
    static int usualPlace(const struct Case *c, int low, int high) {
        const int a = place(c, low, high);
        const int b = place(c, low, high);
        if (a == b) return a;
        const int d = place(c, low, high);
        return a < b ? (d < a ? a : d > b ? b : d) : (d < b ? b : d > a ? a : d);
    }

    static int s_anchor;
    static const struct Case s_first = {"dLSAME", dLSAME, LSAME, AT(READ1), AT(READ2), 0x2000, 0, 0};

    // Where a sample that starts with an edge of SPUSTAT bit 11 is in a pair of samples.
    static uint32_t edgeTick(void) {
        now();
        const uint16_t seen = edge();
        s_time += (uint16_t)(seen - (uint16_t)s_time);
        return s_time % (2 * SAMPLE);
    }

    // now() misses turns of the counter while something is printed. Each one moves the edge by 65536 ticks, 64 more
    // than whole pairs. Anything less is only how late the edge is seen.
    static void correctEdge(void) {
        const uint32_t off = (edgeTick() + 2 * SAMPLE - s_edge) % (2 * SAMPLE);
        s_edge = (s_edge + (off + 32) / 64 * 64) % (2 * SAMPLE);
    }

    #define MOST_CASES 8
    // Prints only after the last measurement, for now() to see every turn of the counter.
    static int inPlace(const struct Case *cases, unsigned count) {
        int at[MOST_CASES];
        s_timeouts = 0;
        correctEdge();
        for (unsigned i = 0; i < count; i++) {
            const int expected = s_anchor + cases[i].place;
            at[i] = usualPlace(&cases[i], expected - 30, expected + 30);
        }
        int good = !s_timeouts;
        for (unsigned i = 0; i < count; i++) {
            const int off = at[i] - s_anchor - cases[i].place;
            ramsyscall_printf("%s: %d ticks after dLSAME, should be %d\n", cases[i].name, at[i] - s_anchor,
                              cases[i].place);
            // A write reaches the SPU up to 5 ticks from where it is meant to on a SCPH-1001.
            if ((at[i] < 0) || (off < -5) || (off > 5)) good = 0;
            // The unit reads one register after the other, so what is well apart has to come in order.
            for (unsigned j = 0; j < count; j++) {
                if ((cases[j].place >= cases[i].place + 9) && (at[j] <= at[i])) {
                    ramsyscall_printf("%s is not after %s\n", cases[j].name, cases[i].name);
                    good = 0;
                }
            }
        }
        return good;
    }
    #define CHECK(cases) \
        _Static_assert(sizeof(cases) / sizeof(cases[0]) <= MOST_CASES, "too many cases"); \
        cester_assert_true(inPlace(cases, sizeof(cases) / sizeof(cases[0])))
)

CESTER_BEFORE_ALL(reverb_turns_tests,
    // An interrupt handler would hold up what is timed here.
    IMASK = 0;
    COUNTERS[2].mode = 0x0200;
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
    SPU_REVERB_EN_LOW = 4;
    SPU_REVERB_EN_HIGH = 0;
    SPU_RAM_DTC = 4;
    for (int i = 0; i < 24; i++) {
        SPU_VOICES[i].volumeLeft = SPU_VOICES[i].volumeRight = 0;
        SPU_VOICES[i].adsrHi = 0;
    }
    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xffff;
    samples(200);
    // A level that stays, for the input.
    for (int i = 0; i < 64; i++) s_block[i] = (i & 15) == 0 ? 0 : (i & 15) == 1 ? 7 : 0x77;
    dma(0x1080, s_block, sizeof(s_block), 0);
    SPU_VOICES[2].volumeLeft = SPU_VOICES[2].volumeRight = 0x3fff;
    SPU_VOICES[2].sampleRate = 0x1000;
    SPU_VOICES[2].sampleStartAddr = 0x1080 >> 3;
    SPU_VOICES[2].adsrLo = 0x00ff;
    SPU_VOICES[2].adsrHi = 0x1fc0;
    SPU_KEY_ON_LOW = 4;
    samples(100);
    // The start of a sample of the pair, as SPUSTAT shows it.
    for (int i = 0; i < 64; i++) {
        const uint32_t tick = edgeTick();
        // The earliest one: the loop may see it a little late.
        if ((i == 0) || (((tick + 2 * SAMPLE - s_edge) % (2 * SAMPLE)) > SAMPLE)) s_edge = tick;
    }
    // Whether that is a sample with the left side differs from one run to the next, so all is counted from one register.
    s_anchor = usualPlace(&s_first, 100, 100 + 2 * SAMPLE);
    ramsyscall_printf("dLSAME at %d\n", s_anchor);
)

CESTER_TEST(aRegisterCountsFromSomeTick, reverb_turns_tests,
    cester_assert_int_eq(0, s_timeouts);
    cester_assert_int_ge(s_anchor, 0);
)

CESTER_TEST(leftSideInOrder, reverb_turns_tests,
    static const struct Case cases[] = {
        {"mLSAME", mLSAME, LSAME, AT(0), AT(4), 0x800, 1, 3},
        {"dRDIFF", dRDIFF, LDIFF, AT(READ1), AT(READ2), 0x2000, 0, 3},
        {"mLDIFF", mLDIFF, LDIFF, AT(2), AT(6), 0x800, 1, 6},
        {"mLCOMB1", mLCOMB1, LAPF1, AT(READ1), AT(READ2), 0x2000, 0, 6},
        {"mLCOMB3", mLCOMB3, LAPF1, AT(READ1), AT(READ2), 0x2000, 0, 9},
        {"dAPF1", dAPF1, LAPF1, AT(28 - READ1), AT(28 - READ2), 0x2000, 0, 9},
        {"mLAPF1", mLAPF1, LAPF1, AT(28), AT(32), 0x800, 1, 12},
        {"mLAPF2", mLAPF2, LAPF2, AT(30), AT(34), 0x800, 1, 12},
    };
    CHECK(cases);
)

CESTER_TEST(rightSideASampleLater, reverb_turns_tests,
    static const struct Case cases[] = {
        {"dRSAME", dRSAME, RSAME, AT(READ1), AT(READ2), 0x2000, 0, 96},
        {"mRDIFF", mRDIFF, RDIFF, AT(3), AT(7), 0x800, 1, 102},
        {"mRCOMB1", mRCOMB1, RAPF1, AT(READ1), AT(READ2), 0x2000, 0, 102},
        {"mRCOMB3", mRCOMB3, RAPF1, AT(READ1), AT(READ2), 0x2000, 0, 105},
        {"mRAPF2", mRAPF2, RAPF2, AT(31), AT(35), 0x800, 1, 108},
    };
    CHECK(cases);
)

CESTER_TEST(volumesAreReadForEachSide, reverb_turns_tests,
    static const struct Case cases[] = {
        {"vLIN", vLIN, LSAME, 0, 0x7fff, 0, 0, 3},
        {"vRIN", vRIN, RSAME, 0, 0x7fff, 0, 0, 99},
        {"vCOMB1 left", vCOMB1, LAPF1, 0, 0x7fff, 0, 0, 6},
        {"vCOMB1 right", vCOMB1, RAPF1, 0, 0x7fff, 0, 0, 102},
        {"vAPF2 left", vAPF2, LAPF2, 0, 0x8000, 0, 0, 12},
        {"vAPF2 right", vAPF2, RAPF2, 0, 0x8000, 0, 0, 108},
    };
    CHECK(cases);
)

// The unit goes on to the next address after the right side. A new mBASE from before that is one address in when
// the left side gets to it.
CESTER_TEST(theAddressGoesOnAfterTheRightSide, reverb_turns_tests,
    static const struct Case cases[] = {{"mBASE", mBASE, LSAME, 0, 0, 0x800, 1, 117}};
    CHECK(cases);
)
