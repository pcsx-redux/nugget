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

// SPUCNT bit 15 at 0, the SPU off. The envelope of a voice is 0 from its next turn on, and the voices
// do not come back with the bit. A key-on written while it is 0 restarts the readout and clears
// ENDX, but is only heard if the bit is back before the key-on takes hold, one to three samples
// after the write. IRQ9 is acknowledged and does not come, and DMA4 waits. All the rest goes on:
// the readout, volume sweeps, the capture buffers, the reverb work area.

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
#define BLOCKS 64
#define MIDDLE (SAMPLE + 32 * 16)
#define PARKED 0x3000u
#define AREA 0x7c000u
#define AREA_SIZE 2048
// The capture buffer of voice 1.
#define CAPTURE 0x0800u
#define CAPTURE_SIZE 512

#define CAPTURE_MODE (*(volatile uint16_t *)0x1f801dac)

// clang-format off

CESTER_BODY(
static uint8_t s_blocks[BLOCKS * 16] __attribute__((aligned(4)));
static uint16_t s_area[AREA_SIZE] __attribute__((aligned(4)));

// Voice 1 plays a loop of 64 blocks, 1792 samples or about 640 lines long.
static void setup(void) {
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
    spu_park_reverb();
    spu_park_voices(PARKED);
    for (int i = 0; i < BLOCKS * 16; i++) s_blocks[i] = (i & 15) > 1 ? 0x44 : 0;
    s_blocks[1] = 4;
    s_blocks[(BLOCKS - 1) * 16 + 1] = 3;
    spu_dma_write(SAMPLE, s_blocks, sizeof(s_blocks));
    SPU_VOICES[1].volumeLeft = 0x3fff;
    SPU_VOICES[1].volumeRight = 0x3fff;
    SPU_VOICES[1].sampleRate = 0x1000;
    SPU_VOICES[1].sampleStartAddr = SAMPLE >> 3;
    SPU_VOICES[1].adsrLo = 0x00ff;
    SPU_VOICES[1].adsrHi = 0x1fc0;
    lines(20);
    SPU_KEY_ON_LOW = 2;
    lines(700);
}

// Lines from one passage of voice 1 through the middle of its sample to the next, with the SPU
// off, or on, for 300 lines of it.
static int roundTrip(uint16_t control, int keyOnAt) {
    SPU_IRQ_ADDR = MIDDLE >> 3;
    SPU_CTRL = 0xc040;
    restartLines();
    while (!(SPU_STATUS & 0x40) && LINE < 2000);
    restartLines();
    SPU_CTRL = control;
    while (LINE < keyOnAt);
    if (keyOnAt) SPU_KEY_ON_LOW = 2;
    while (LINE < 300);
    SPU_CTRL = 0xc040;
    while (!(SPU_STATUS & 0x40) && LINE < 3000);
    const int result = LINE;
    SPU_CTRL = 0xc000;
    return result;
}
)

CESTER_TEST(the_envelope_goes_to_0_and_stays, spu_off,
    setup();
    const int before = ENVX(1);
    SPU_CTRL = 0x4000;
    lines(3);
    const int off = ENVX(1);
    lines(100);
    SPU_CTRL = 0xc000;
    lines(100);
    const int after = ENVX(1);
    SPU_KEY_ON_LOW = 2;
    lines(100);
    const int again = ENVX(1);
    ramsyscall_printf("OBS spu-off envelope: %x, off %x, on %x, new key-on %x\n", before, off, after, again);
    cester_assert_int_ge(before, 0x7000);
    cester_assert_int_eq(0, off);
    cester_assert_int_eq(0, after);
    cester_assert_int_ge(again, 0x7000);
)

CESTER_TEST(a_key_on_needs_the_spu_on, spu_off,
    setup();
    int early = 0;
    int late = 0;
    for (int i = 0; i < 16; i++) {
        SPU_CTRL = 0x4000;
        lines(5);
        for (volatile int j = 0; j < i * 3; j++);
        SPU_KEY_ON_LOW = 2;
        SPU_CTRL = 0xc000;
        lines(30);
        early += ENVX(1) != 0;
        SPU_CTRL = 0x4000;
        lines(5);
        SPU_KEY_ON_LOW = 2;
        lines(3);
        SPU_CTRL = 0xc000;
        lines(30);
        late += ENVX(1) != 0;
    }
    ramsyscall_printf("OBS spu-off key-on: %d of 16 at once, %d of 16 after 3 lines\n", early, late);
    cester_assert_int_eq(16, early);
    cester_assert_int_eq(0, late);
)

CESTER_TEST(the_readout_goes_on, spu_off,
    setup();
    const int on = roundTrip(0xc000, 0);
    setup();
    const int off = roundTrip(0x4000, 0);
    setup();
    const int restarted = roundTrip(0x4000, 200);
    ramsyscall_printf("OBS spu-off readout: %d lines on, %d off, %d with a key-on at 200\n", on, off, restarted);
    // The loop is about 640 lines long. Without an interrupt it is 3000.
    cester_assert_int_ge(on, 600);
    cester_assert_int_le(on, 680);
    cester_assert_int_ge(off, on - 4);
    cester_assert_int_le(off, on + 4);
    cester_assert_int_ge(restarted, 510);
    cester_assert_int_le(restarted, 530);
)

CESTER_TEST(a_key_on_clears_endx, spu_off,
    setup();
    SPU_CTRL = 0x4000;
    lines(3);
    const int before = ENDX_LOW & 2;
    SPU_KEY_ON_LOW = 2;
    lines(3);
    const int after = ENDX_LOW & 2;
    SPU_CTRL = 0xc000;
    cester_assert_int_eq(2, before);
    cester_assert_int_eq(0, after);
)

CESTER_TEST(no_interrupt, spu_off,
    setup();
    SPU_IRQ_ADDR = MIDDLE >> 3;
    SPU_CTRL = 0xc040;
    lines(900);
    const int on = SPU_STATUS & 0x40;
    SPU_CTRL = 0x4040;
    lines(3);
    const int cleared = SPU_STATUS & 0x40;
    lines(900);
    const int off = SPU_STATUS & 0x40;
    SPU_CTRL = 0xc000;
    cester_assert_int_eq(0x40, on);
    cester_assert_int_eq(0, cleared);
    cester_assert_int_eq(0, off);
)

CESTER_TEST(dma_waits, spu_off,
    setup();
    for (int i = 0; i < 32; i++) s_area[i] = 0x2200 + i;
    SPU_CTRL = 0x4000;
    lines(3);
    SPU_RAM_DTA = AREA >> 3;
    lines(1);
    SPU_CTRL = 0x4020;
    lines(3);
    HW_U32(0x1f801014) = (HW_U32(0x1f801014) & 0xf0ffffff) | 0x20000000;
    DMA_BARRIER();
    DMA_CTRL[DMA_SPU].MADR = (uint32_t)s_area & 0x1fffffff;
    DMA_CTRL[DMA_SPU].BCR = (2 << 16) | 0x08;
    DMA_CTRL[DMA_SPU].CHCR = 0x01000201;
    lines(50);
    const uint32_t offBusy = DMA_CTRL[DMA_SPU].CHCR & 0x01000000;
    const uint32_t offLeft = DMA_CTRL[DMA_SPU].BCR >> 16;
    SPU_CTRL = 0xc020;
    lines(50);
    const uint32_t onBusy = DMA_CTRL[DMA_SPU].CHCR & 0x01000000;
    DMA_CTRL[DMA_SPU].CHCR = 0;
    SPU_CTRL = 0xc000;
    lines(3);
    for (int i = 0; i < 32; i++) s_area[i] = 0;
    spu_dma_read(AREA, s_area, 64);
    int wrong = 0;
    for (int i = 0; i < 32; i++) wrong += ((volatile uint16_t *)s_area)[i] != 0x2200 + i;
    ramsyscall_printf("OBS spu-off dma: busy %x, %d blocks left, then busy %x, %d wrong\n", offBusy, offLeft, onBusy,
                      wrong);
    cester_assert_uint_eq(0x01000000, offBusy);
    cester_assert_uint_eq(2, offLeft);
    cester_assert_uint_eq(0, onBusy);
    cester_assert_int_eq(0, wrong);
)

CESTER_TEST(sweeps_capture_and_work_area_go_on, spu_off,
    setup();
    volatile uint16_t *reverb = (volatile uint16_t *)SPU_REVERB;
    for (int i = 0; i < 32; i++) reverb[i] = 0;
    // All writes but one go just ahead of the first, so the area shows how far it came.
    reverb[11] = reverb[18] = reverb[19] = reverb[26] = reverb[27] = reverb[28] = reverb[29] = 1;
    for (int i = 0; i < AREA_SIZE; i++) s_area[i] = 0x1234;
    spu_dma_write(AREA, s_area, sizeof(s_area));
    CAPTURE_MODE = 4;
    SPU_VOICES[2].volumeLeft = 0;
    lines(10);
    spu_dma_write(CAPTURE, s_area, CAPTURE_SIZE * 2);
    SPU_VOICES[2].volumeLeft = 0x8040;
    SPU_REVERB_ADDR = AREA >> 3;
    SPU_CTRL = 0x4080;
    int halves = 0;
    int last = SPU_STATUS & 0x800;
    const int sweepStart = VOLX_LEFT(2);
    restartLines();
    while (LINE < 600) {
        const int now = SPU_STATUS & 0x800;
        halves += now != last;
        last = now;
    }
    const int sweepEnd = VOLX_LEFT(2);
    SPU_CTRL = 0xc000;
    SPU_VOICES[2].volumeLeft = 0;
    lines(3);
    spu_dma_read(AREA, s_area, sizeof(s_area));
    int written = 0;
    for (int i = 0; i < AREA_SIZE; i++) written += ((volatile uint16_t *)s_area)[i] != 0x1234;
    spu_dma_read(CAPTURE, s_area, CAPTURE_SIZE * 2);
    int captured = 0;
    for (int i = 0; i < CAPTURE_SIZE; i++) captured += ((volatile uint16_t *)s_area)[i] != 0x1234;
    ramsyscall_printf("OBS spu-off while off: sweep %x to %x, %d capture halves, %d captured, %d of work area\n",
                      sweepStart, sweepEnd, halves, captured, written);
    cester_assert_int_ge(sweepEnd - sweepStart, 350);
    cester_assert_int_le(sweepEnd - sweepStart, 380);
    cester_assert_int_ge(halves, 6);
    cester_assert_int_le(halves, 7);
    cester_assert_int_eq(CAPTURE_SIZE, captured);
    cester_assert_int_ge(written, 830);
    cester_assert_int_le(written, 860);
)
