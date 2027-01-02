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

// When a voice reads its sample. It reads one halfword, 4 samples, at a time: at the start of an
// output sample, if 4 or fewer of the samples it holds have not been used yet. Every effect of a
// block comes with one of these reads. The header counts with the first of the seven: the repeat
// address register follows a loop start there, and an end block in front of it has the repeat
// address read there. The last one ends a note that has no repeat. IRQ9 and ENDX show one output
// sample later. New sample data counts from the first halfword read after it was written.
//
// The header is read again for every output sample, and changes to it count at once: a loop start
// at any time until the next block is read, the end of a note from the last halfword on, and the
// jump to the repeat address when the next block is read.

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
#include "tests/spu/spu-dma-write.h"
#include "tests/spu/spu-test-util.h"

#define SAMPLE 0x20000u
#define PARKED 0x30000u
#define LSAX(v) (*(volatile uint16_t *)(0x1f801c0e + (v) * 16))
// Root counter 2 at an eighth of the system clock.
#define TICKS 96u
// How far a time may be off, in ticks. The consoles are within -14 and +5.
#define TOLERANCE 32

// clang-format off

CESTER_BODY(
static uint16_t s_data[64] __attribute__((aligned(4)));
static int16_t s_ring[512] __attribute__((aligned(4)));
static const uint16_t c_pitches[4] = {0x0100, 0x0400, 0x1000, 0x2000};

static uint16_t now(void) { return (uint16_t)COUNTERS[2].value; }
static void until(uint16_t origin, unsigned ticks) { while ((uint16_t)(now() - origin) < ticks); }
static void samples(unsigned count) {
    while (count) {
        const unsigned some = count > 500 ? 500 : count;
        until(now(), TICKS * some);
        count -= some;
    }
}

static void setup(void) {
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
    spu_park_reverb();
    spu_park_voices(PARKED);
}

// Eight blocks: plain, loop start, plain, an end block with these flags, and four plain ones.
static void blocks(unsigned end) {
    for (int i = 0; i < 64; i++) s_data[i] = (i & 7) ? 0x1111 : 0;
    s_data[8] = 0x0400;
    s_data[24] = end << 8;
    spu_dma_write(SAMPLE, s_data, sizeof(s_data));
}

static void quiet(void) {
    SPU_CTRL = 0xc000;
    SPU_VOICES[1].adsrHi = 0;
    SPU_KEY_OFF_LOW = 2;
    samples(30);
}

// Keys voice 1 on and gives the time of its first envelope step.
static uint16_t start(unsigned pitch) {
    SPU_VOICES[1].volumeLeft = 0;
    SPU_VOICES[1].volumeRight = 0;
    SPU_VOICES[1].sampleRate = pitch;
    SPU_VOICES[1].sampleStartAddr = SAMPLE >> 3;
    SPU_VOICES[1].adsrLo = 0x00ff;
    SPU_VOICES[1].adsrHi = 0x1fdf;
    LSAX(1) = PARKED >> 3;
    samples(3);
    SPU_KEY_ON_LOW = 2;
    int left = 0x10000;
    while (!ENVX(1) && --left);
    const uint16_t time = now();
    if (!left) s_timeouts++;
    return time;
}

static unsigned since(uint16_t *last, uint32_t *total) {
    const uint16_t t = now();
    *total += (uint16_t)(t - *last);
    *last = t;
    return *total;
}

// The read of a halfword of the note, in ticks from the first envelope step. IRQ9 and ENDX: late is 1.
static int readOf(unsigned halfword, unsigned pitch, int late) {
    const unsigned position = (4 * halfword - 8) * 0x1000;
    return ((int)((position + pitch - 1) / pitch) - 1 + late) * (int)TICKS;
}

static int near(int got, int expected) {
    return got >= expected - TOLERANCE && got <= expected + TOLERANCE;
}

static void capture(void) {
    spu_dma_read(0x0800, s_ring, sizeof(s_ring));
    samples(32);
}

static uint16_t play(uint16_t t, unsigned count, unsigned each) {
    for (; count; count--) {
        until(t, each);
        t += each;
    }
    return t;
}

// Block 2 goes from loud to loud and negative, this many of its note's samples after the first
// envelope step. Gives how much of the block is heard with the old and with the new data.
static void replace(unsigned after, int *old, int *fresh) {
    for (int i = 0; i < 64; i++) s_data[i] = 0;
    spu_dma_write(SAMPLE, s_data, sizeof(s_data));
    for (int i = 1; i < 8; i++) s_data[i] = 0x7777;
    spu_dma_write(SAMPLE + 32, s_data, 64);
    for (int i = 1; i < 8; i++) s_data[i] = 0x9999;
    quiet();
    samples(600);
    const uint16_t t = play(start(0x0100), after, TICKS * 16);
    spu_dma_write(SAMPLE + 32, s_data, 64);
    play(t, 86 - after, TICKS * 16);
    capture();
    *old = 0;
    *fresh = 0;
    for (int i = 0; i < 512; i++) {
        if (s_ring[i] > 0x1000) ++*old;
        if (s_ring[i] < -0x1000) ++*fresh;
    }
    ramsyscall_printf("OBS spu-read-ahead data written at %d: %d old, %d new\n", after, *old, *fresh);
}
)

CESTER_BEFORE_ALL(spu_read_ahead,
    // An interrupt handler would hold up what is timed here.
    IMASK = 0;
)

CESTER_BEFORE_EACH(spu_read_ahead, testname, testindex,
    s_timeouts = 0;
)

CESTER_TEST(loop_start_and_end, spu_read_ahead,
    setup();
    for (unsigned end = 3; end != (unsigned)-1; end -= 2) {
        blocks(end);
        for (int p = 0; p < 4; p++) {
            const unsigned pitch = c_pitches[p];
            quiet();
            uint16_t last = start(pitch);
            uint32_t total = 0;
            int loop = -1;
            int endx = -1;
            int envx = -1;
            while (total < TICKS * 2400) {
                const int t = since(&last, &total);
                if (loop < 0 && LSAX(1) == (SAMPLE + 16) >> 3) loop = t;
                if (endx < 0 && (ENDX_LOW & 2)) endx = t;
                if (envx < 0 && !ENVX(1)) envx = t;
                if (endx >= 0 && (end == 3 || envx >= 0)) break;
            }
            ramsyscall_printf("OBS spu-read-ahead end %d pitch %x: loop address %d, ENDX %d, silent %d\n", end, pitch,
                              loop, endx, envx);
            const int loopRight = near(loop, readOf(7, pitch, 0));
            const int endxRight = near(endx, readOf(27, pitch, 1));
            const int envxRight = end == 3 ? envx < 0 : near(envx, readOf(27, pitch, 0));
            cester_assert_int_eq(1, loopRight);
            cester_assert_int_eq(1, endxRight);
            cester_assert_int_eq(1, envxRight);
        }
    }
    cester_assert_int_eq(0, s_timeouts);
)

CESTER_TEST(interrupts, spu_read_ahead,
    setup();
    blocks(3);
    for (int p = 0; p < 4; p++) {
        const unsigned pitch = c_pitches[p];
        // Every 8 bytes from block 1 on.
        for (unsigned unit = 2; unit < 8; unit++) {
            quiet();
            SPU_IRQ_ADDR = 0x7fff8 >> 3;
            uint16_t last = start(pitch);
            uint32_t total = 0;
            int hit = -1;
            SPU_IRQ_ADDR = (SAMPLE >> 3) + unit;
            SPU_CTRL = 0xc040;
            while (total < TICKS * 2400) {
                const int t = since(&last, &total);
                if (!(SPU_STATUS & 0x40)) continue;
                hit = t;
                break;
            }
            SPU_CTRL = 0xc000;
            const unsigned halfword = (unit >> 1) * 7 + (unit & 1) * 3;
            ramsyscall_printf("OBS spu-read-ahead pitch %x unit %d: IRQ9 at %d\n", pitch, unit, hit);
            const int right = near(hit, readOf(halfword, pitch, 1));
            cester_assert_int_eq(1, right);
        }
    }
    cester_assert_int_eq(0, s_timeouts);
)

CESTER_TEST(new_data, spu_read_ahead,
    int old;
    int fresh;
    setup();
    // The first halfword of block 2 is read 48 samples in, the last one 72.
    replace(46, &old, &fresh);
    cester_assert_int_eq(0, old);
    cester_assert_int_ge(fresh, 430);
    replace(49, &old, &fresh);
    cester_assert_int_ge(old, 1);
    cester_assert_int_ge(fresh, 380);
    cester_assert_int_le(fresh, 402);
    replace(61, &old, &fresh);
    cester_assert_int_ge(old, 200);
    cester_assert_int_ge(fresh, 188);
    cester_assert_int_le(fresh, 210);
    replace(74, &old, &fresh);
    cester_assert_int_ge(old, 430);
    cester_assert_int_eq(0, fresh);
    cester_assert_int_eq(0, s_timeouts);
)

// Block 1 ends and repeats. The repeat address changes from a sample that ends to one that loops.
CESTER_TEST(repeat_address, spu_read_ahead,
    setup();
    for (int i = 0; i < 64; i++) s_data[i] = 0;
    s_data[8] = 0x0300;
    s_data[32] = 0x0100;
    spu_dma_write(SAMPLE, s_data, sizeof(s_data));
    for (int p = 0; p < 2; p++) {
        const unsigned each = TICKS * 0x1000 / c_pitches[p];
        // Block 2 would be read 48 samples in.
        for (unsigned after = 46; after < 51; after += 3) {
            quiet();
            uint16_t t = start(c_pitches[p]);
            LSAX(1) = (SAMPLE + 64) >> 3;
            t = play(t, after, each);
            LSAX(1) = PARKED >> 3;
            play(t, 90 - after, each);
            const int plays = ENVX(1) != 0;
            ramsyscall_printf("OBS spu-read-ahead pitch %x repeat address at %d: %s\n", c_pitches[p], after,
                              plays ? "new" : "old");
            cester_assert_int_eq(after < 48, plays);
        }
    }
    cester_assert_int_eq(0, s_timeouts);
)

CESTER_BODY(
// One halfword through the FIFO, with IRQ9 left on.
static void poke(uint32_t address, uint16_t value) {
    SPU_RAM_DTA = address >> 3;
    *(volatile uint16_t *)0x1f801da8 = value;
    SPU_CTRL = 0xc050;
    for (int i = 0; i < 0x1000 && (SPU_STATUS & 0x400); i++);
    until(now(), TICKS);
    SPU_CTRL = 0xc040;
}

typedef struct {
    uint16_t from;
    uint16_t to;
    int at;
    // In output samples, -1 for never.
    int loop;
    int endx;
    int silent;
    int next;
} Change;

static const Change c_changes[12] = {
    {0x0000, 0x0100, 1136, -1, 1151, 1150, -1},   {0x0000, 0x0100, 1180, -1, -1, 1180, -1},
    {0x0000, 0x0100, 1228, -1, -1, -1, 1215},     {0x0100, 0x0000, 1136, -1, -1, -1, 1215},
    {0x0100, 0x0000, 1180, -1, 1151, 1150, 1215}, {0x0100, 0x0000, 1228, -1, 1151, 1150, -1},
    {0x0000, 0x0300, 1180, -1, -1, -1, -1},       {0x0300, 0x0000, 1180, -1, 1151, -1, 1215},
    {0x0300, 0x0100, 1180, -1, 1151, 1180, -1},   {0x0000, 0x0400, 700, 767, -1, -1, 1215},
    {0x0000, 0x0400, 1000, 1000, -1, -1, 1215},   {0x0000, 0x0400, 1228, -1, -1, -1, 1215},
};

static int isAt(int got, int expected) {
    if (expected < 0) return got < 0;
    return got >= expected - 3 && got <= expected + 3;
}
)

// Block 2 at a pitch of 100h: its header is read from 767 on, the last halfword at 1151, block 3 at 1215.
CESTER_TEST(a_header_changed_under_the_voice, spu_read_ahead,
    setup();
    for (int i = 0; i < 12; i++) {
        const Change *change = &c_changes[i];
        for (int k = 0; k < 64; k++) s_data[k] = 0;
        s_data[16] = change->from;
        s_data[24] = 0x0300;
        spu_dma_write(SAMPLE, s_data, sizeof(s_data));
        quiet();
        SPU_IRQ_ADDR = (SAMPLE + 48) >> 3;
        uint16_t last = start(0x0100);
        uint32_t total = 0;
        int loop = -1;
        int endx = -1;
        int silent = -1;
        int next = -1;
        int written = 0;
        SPU_CTRL = 0xc040;
        while (total < TICKS * 1400) {
            const int t = since(&last, &total) / TICKS;
            if (!written && t >= change->at) {
                poke(SAMPLE + 32, change->to);
                written = 1;
            }
            if (loop < 0 && LSAX(1) == (SAMPLE + 32) >> 3) loop = t;
            if (endx < 0 && (ENDX_LOW & 2)) endx = t;
            if (silent < 0 && !ENVX(1)) silent = t;
            if (next < 0 && (SPU_STATUS & 0x40)) next = t;
        }
        SPU_CTRL = 0xc000;
        ramsyscall_printf("OBS spu-read-ahead header %x to %x at %d: loop address %d, ENDX %d, silent %d, next %d\n",
                          change->from, change->to, change->at, loop, endx, silent, next);
        const int right = isAt(loop, change->loop) && isAt(endx, change->endx) && isAt(silent, change->silent) &&
                          isAt(next, change->next);
        cester_assert_int_eq(1, right);
    }
    cester_assert_int_eq(0, s_timeouts);
)

// Enabling IRQ9 counts for what is read after it, and shows one output sample later. So it comes again
// for the same halfword up to two samples before the voice reads on.
CESTER_TEST(an_interrupt_enabled_again, spu_read_ahead,
    setup();
    blocks(3);
    for (int p = 1; p < 4; p++) {
        for (int half = 0; half < 2; half++) {
            // How long the voice stays on it, in ticks.
            const int length = (int)TICKS * (half ? 4 : 28) * 0x1000 / c_pitches[p];
            for (int late = 0; late < 2; late++) {
                const int after = length - (int)TICKS * 2 + (late ? 32 : -48);
                if (after < 24) continue;
                quiet();
                SPU_IRQ_ADDR = ((SAMPLE + 32) >> 3) + half;
                start(c_pitches[p]);
                SPU_CTRL = 0xc040;
                int left = 0x40000;
                while (!(SPU_STATUS & 0x40) && --left);
                const uint16_t seen = now();
                SPU_CTRL = 0xc000;
                if (!left) s_timeouts++;
                until(seen, after);
                SPU_CTRL = 0xc040;
                until(now(), TICKS * 4);
                const int again = (SPU_STATUS & 0x40) != 0;
                SPU_CTRL = 0xc000;
                ramsyscall_printf("OBS spu-read-ahead pitch %x half %d enabled again %d ticks later: %d\n", c_pitches[p],
                                  half, after, again);
                cester_assert_int_eq(late ? 0 : 1, again);
            }
        }
    }
    cester_assert_int_eq(0, s_timeouts);
)

// A second key-on while the first note comes to its loop start. The old note reads up to the sample its level
// goes to 0 on, that one included, and what it reads there still counts. A written address
// holds there, but a write right after the key-on does not hold in the new note.
CESTER_TEST(a_key_on_while_the_old_note_reads, spu_read_ahead,
    setup();
    blocks(3);
    const int read = readOf(7, 0x1000, 0);
    int wrong = 0;
    int atTheRead = 0;
    int overwritten = 0;
    int held = 0;
    for (int half = 24; half < 52; half++) {
        for (int kind = 0; kind < 4; kind++) {
            quiet();
            const uint16_t t = start(0x1000);
            // The plain blocks after the end have no loop start, the parked sample has.
            SPU_VOICES[1].sampleStartAddr = (kind == 3 ? PARKED : SAMPLE + 64) >> 3;
            if (kind == 1) LSAX(1) = 0x4100;
            until(t, half * TICKS / 2);
            SPU_KEY_ON_LOW = 2;
            if (kind >= 2) LSAX(1) = 0x4100;
            for (int i = 0; i < 0x10000 && ENVX(1); i++);
            const int gone = (uint16_t)(now() - t);
            const uint16_t loop = LSAX(1);
            // A key-off right after a key-on is lost.
            samples(8);
            if (kind == 3) {
                if (LSAX(1) != PARKED >> 3) held++;
                continue;
            }
            if (kind) {
                if (loop != 0x4100) overwritten++;
                continue;
            }
            const int moved = loop == (SAMPLE + 16) >> 3;
            if (near(gone, read)) atTheRead++;
            if (moved != (gone >= read - TOLERANCE)) {
                wrong++;
                ramsyscall_printf("OBS spu-read-ahead second key-on: old note gone at %d, read at %d, moved %d, address %x\n", gone, read, moved, loop);
            }
        }
    }
    ramsyscall_printf("OBS spu-read-ahead second key-on: wrong %d, right at the read %d, overwritten %d, held %d\n", wrong, atTheRead, overwritten, held);
    cester_assert_int_eq(0, wrong);
    cester_assert_int_ge(atTheRead, 1);
    cester_assert_int_eq(0, overwritten);
    cester_assert_int_eq(0, held);
    cester_assert_int_eq(0, s_timeouts);
)

// A key-on reads the header of the first block on its own, for the first time four output samples
// before the first step of the envelope. The interrupt shows one after that. The key-on goes to
// different places in the two samples between two looks at the key registers.
CESTER_TEST(interrupt_at_the_first_block, spu_read_ahead,
    setup();
    blocks(3);
    for (int n = 0; n < 8; n++) {
        quiet();
        SPU_VOICES[1].sampleRate = n & 1 ? 0x1000 : 0x0100;
        SPU_VOICES[1].sampleStartAddr = SAMPLE >> 3;
        // The voice may still be in that block.
        SPU_IRQ_ADDR = 0x7fff8 >> 3;
        SPU_VOICES[1].adsrLo = 0x00ff;
        SPU_VOICES[1].adsrHi = 0x1fdf;
        samples(3);
        until(edge(), TICKS * 8 + 24 * n);
        const uint16_t origin = now();
        SPU_KEY_ON_LOW = 2;
        SPU_IRQ_ADDR = SAMPLE >> 3;
        SPU_CTRL = 0xc040;
        int early = (SPU_STATUS & 0x40) != 0;
        int hit = -1;
        int step = -1;
        for (int i = 0; i < 0x10000 && step < 0; i++) {
            const int t = (uint16_t)(now() - origin);
            if (hit < 0 && (SPU_STATUS & 0x40)) hit = t;
            if (ENVX(1)) step = t;
        }
        SPU_CTRL = 0xc000;
        ramsyscall_printf("OBS spu-read-ahead key-on %d: IRQ9 after %d, first step after %d\n", 24 * n, hit, step);
        const int right = !early && hit >= 0 && step >= 0 && near(step - hit, 3 * TICKS);
        cester_assert_int_eq(1, right);
    }
    cester_assert_int_eq(0, s_timeouts);
)
