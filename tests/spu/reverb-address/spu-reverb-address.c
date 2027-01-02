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

// Where the reverb unit goes for an offset that is negative or larger than its
// work area. The hardware adds the offset to the buffer address and wraps once, at
// the top of sound RAM:
//
//   address = buffer + (offset AND 7FFFFh)
//   if address > 7FFFFh then address = (address - 80000h + mBASE*8) AND 7FFFEh
//
// so both kinds end up below the work area. Writing mBASE puts the buffer address
// back at the start of the area, even with the value it already has.
//
// All volumes are 0, which turns the reverb formula into copies: [mLDIFF] is
// loaded from [mLDIFF-2], [mLSAME] from [mLSAME-2] and [mLAPF2] from
// [mLAPF1-dAPF1]. Every halfword starts out with a value of its own, so what a
// cell holds after the run tells where it was read from.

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

#define BASE 0xfa00u
#define AREA (BASE * 8)
#define WINDOW 256
// Steps checked in a window. The run may start one late.
#define FIRST_STEP 2
#define LAST_STEP 100

// clang-format off

CESTER_BODY(
// Offsets far enough apart that no two of them share a window.
static const uint16_t kRegisters[32] = {
    0x0000, 0x0000, 0, 0, 0, 0, 0, 0, 0, 0, 0x0100, 0x0180, 0x0001, 0x0001, 0x0001, 0x0001,
    0x0001, 0x0001, 0x0080, 0x0500, 0x0001, 0x0001, 0x0001, 0x0001, 0x0001, 0x0001, 0x0280, 0x0300,
    0x0380, 0x0480, 0, 0,
};
enum { dAPF1 = 0, mLSAME = 10, mLDIFF = 18, mLAPF1 = 26 };

static uint16_t s_buffer[WINDOW] __attribute__((aligned(4)));

static uint16_t valueAt(uint32_t address) { return (address >> 1) * 0x9e37 + 0x1234; }

static void fill(uint32_t address) {
    for (int i = 0; i < WINDOW; i++) s_buffer[i] = valueAt(address + i * 2);
    spu_dma_write(address, s_buffer, sizeof(s_buffer));
}

static void setup(void) {
    DPCR |= 0x000b0000;
    SPU_CTRL = 0xc000;
    SPU_VOL_MAIN_LEFT = 0;
    SPU_VOL_MAIN_RIGHT = 0;
    SPU_REVERB_LEFT = 0;
    SPU_REVERB_RIGHT = 0;
    SPU_REVERB_EN_LOW = 0;
    SPU_REVERB_EN_HIGH = 0;
    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xffff;
    SPU_RAM_DTC = 4;
    volatile uint16_t *registers = (volatile uint16_t *)SPU_REVERB;
    for (int i = 0; i < 32; i++) registers[i] = kRegisters[i];
}

// Restarts the sweep, and lets it write for 256 steps. The unit works near the end of a sample. With a new base in
// the middle of a step it stores at the new place what it has read at the old one.
static void sweepFrom(uint16_t base) {
    edge();
    SPU_REVERB_ADDR = base;
    SPU_CTRL = 0xc080;
    spu_wait_half(1);
    spu_wait_half(0);
    SPU_CTRL = 0xc000;
}

static void sweep(void) { sweepFrom(BASE); }

// How many cells of the window at `address` do not hold what `source` held. With
// `stride` 2 the source moves along with the window, with 0 one value spreads
// through it because each cell is loaded from the one before.
static int mismatches(const char *name, uint32_t address, uint32_t source, int stride) {
    spu_read_ring(address, (int16_t *)s_buffer);
    int bad = 0;
    for (int i = FIRST_STEP; i < LAST_STEP; i++) {
        const uint16_t v = s_buffer[i];
        // A late start makes the first cell copied the second one.
        const int late = stride == 0 && v == valueAt(source + 2);
        bad += v != valueAt(source + i * stride) && !late;
    }
    ramsyscall_printf("OBS spu-reverb-address %s %05x: mismatches=%d first=%04x want=%04x\n", name, address, bad,
                      s_buffer[FIRST_STEP], valueAt(source + FIRST_STEP * stride));
    return s_timeouts ? -1 : bad;
}
)

CESTER_TEST(offsets_inside_the_area, spu_reverb_address,
    setup();
    SPU_REVERB_ADDR = 0xffff;
    fill(AREA + 0x7e0);
    fill(AREA + 0x800);
    sweep();
    const int bad = mismatches("inside", AREA + 0x800, AREA + 0x7fe, 0);
    cester_assert_int_eq(0, bad);
)

CESTER_TEST(writing_the_same_base_restarts_the_sweep, spu_reverb_address,
    setup();
    for (int i = 0; i < 4; i++) {
        SPU_REVERB_ADDR = BASE;
        for (volatile int wait = 0; wait < 5000 + i * 3000; wait++);
        fill(AREA + 0x7e0);
        fill(AREA + 0x800);
        sweep();
        const int bad = mismatches("restart", AREA + 0x800, AREA + 0x7fe, 0);
        cester_assert_int_eq(0, bad);
    }
)

CESTER_TEST(minus_two_reads_below_the_area, spu_reverb_address,
    setup();
    ((volatile uint16_t *)SPU_REVERB)[mLDIFF] = 0;
    SPU_REVERB_ADDR = 0xffff;
    fill(0x79fe0);
    fill(0x7a000);
    fill(AREA);
    sweep();
    const int bad = mismatches("mLDIFF=0", AREA, 0x79ffe, 2);
    cester_assert_int_eq(0, bad);
)

CESTER_TEST(a_negative_apf_offset_reads_below_the_area, spu_reverb_address,
    setup();
    ((volatile uint16_t *)SPU_REVERB)[mLAPF1] = 0;
    ((volatile uint16_t *)SPU_REVERB)[dAPF1] = 0x40;
    SPU_REVERB_ADDR = 0xffff;
    fill(0x79e00);
    fill(AREA + 0x1c00);
    sweep();
    const int bad = mismatches("mLAPF1<dAPF1", AREA + 0x1c00, 0x79e00, 2);
    cester_assert_int_eq(0, bad);
)

CESTER_TEST(an_offset_past_the_area_writes_below_it, spu_reverb_address,
    setup();
    ((volatile uint16_t *)SPU_REVERB)[mLSAME] = 0x1000;
    SPU_REVERB_ADDR = 0xffff;
    fill(0x01fe0);
    fill(0x02000);
    sweep();
    const int bad = mismatches("mLSAME=1000h", 0x02000, 0x01ffe, 0);
    cester_assert_int_eq(0, bad);
)

// Down to 0, no base turns the unit off.
CESTER_TEST(low_bases_run_too, spu_reverb_address,
    static const uint16_t bases[] = {0x0201, 0x0200, 0x0001, 0x0000};
    for (unsigned i = 0; i < sizeof(bases) / sizeof(bases[0]); i++) {
        setup();
        ((volatile uint16_t *)SPU_REVERB)[mLSAME] = 0x1000;
        const uint32_t address = bases[i] * 8 + 0x8000;
        SPU_REVERB_ADDR = 0xffff;
        fill(address - 0x40);
        fill(address);
        sweepFrom(bases[i]);
        const int bad = mismatches("low base", address, address - 2, 0);
        cester_assert_int_eq(0, bad);
    }
)
