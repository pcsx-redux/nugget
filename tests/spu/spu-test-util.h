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

#pragma once

#include <stdint.h>

#include "common/hardware/counters.h"
#include "common/hardware/dma.h"
#include "common/hardware/hwregs.h"
#include "common/hardware/spu.h"
#include "spu-dma-write.h"

// Registers that common/hardware/spu.h has no name for.
#define ENVX(voice) HW_U16(0x1f801c0c + (voice) * 16)
#define ENDX_LOW HW_U16(0x1f801d9c)
// The volumes as they are now, sweeps included.
#define VOLX_LEFT(voice) HW_U16(0x1f801e00 + (voice) * 4)
#define MAIN_VOLX_LEFT HW_U16(0x1f801db8)

// Root counter 1 counts lines once restartLines() has been called, 2.8 samples each.
#define LINE HW_U16(0x1f801110)
// Root counter 2. The test sets its mode.
#define CLOCK HW_U16(0x1f801120)

// How many times edge() has given up. A test that uses it asserts that it is 0.
static __attribute__((unused)) int s_timeouts = 0;

static __attribute__((unused)) void restartLines(void) { HW_U32(0x1f801114) = 0x0100; }

static __attribute__((unused)) void lines(unsigned count) {
    restartLines();
    while (LINE < count);
}

// Waits for the start of a sample, and gives the value of root counter 2. The first thing a sample does is
// to put SPUSTAT together. Bit 11 is the half of the capture buffers, so it falls once in 512 samples.
static __attribute__((unused)) uint16_t edge(void) {
    int left = 400000;
    while ((SPU_STATUS & 0x0800) == 0 && --left);
    while ((SPU_STATUS & 0x0800) != 0 && --left > 0);
    const uint16_t time = CLOCK;
    if (left <= 0) s_timeouts++;
    return time;
}

// Waits on root counter 2 with mode 0200h, in units of 8 cycles, 96 of them to a sample.
static __attribute__((unused)) void until_tick(uint16_t origin, unsigned ticks) {
    while ((uint16_t)(CLOCK - origin) < ticks);
}
static __attribute__((unused)) void wait_samples(unsigned count) {
    while (count--) until_tick(CLOCK, 96);
}

// Reads `bytes` of sound RAM, a multiple of 64, by DMA.
static __attribute__((unused)) void spu_dma_read(uint32_t address, void *buffer, uint32_t bytes) {
    const uint16_t tsa = address >> 3;
    SPU_RAM_DTA = tsa;
    for (int i = 0; i < 0xf01 && SPU_RAM_DTA != tsa; i++);
    SPU_CTRL = (SPU_CTRL & ~0x0030) | 0x0030;
    for (int i = 0; i < 0xf01 && (SPU_STATUS & 0x0030) != 0x0030; i++);
    HW_U32(0x1f801014) = (HW_U32(0x1f801014) & 0xf0ffffff) | 0x22000000;
    DMA_BARRIER();
    DMA_CTRL[DMA_SPU].MADR = (uint32_t)buffer & 0x1fffffff;
    DMA_CTRL[DMA_SPU].BCR = ((bytes >> 6) << 16) | 0x10;
    DMA_CTRL[DMA_SPU].CHCR = 0x01000200;
    for (int i = 0; i < 0x100000 && (DMA_CTRL[DMA_SPU].CHCR & 0x01000000) != 0; i++);
    SPU_CTRL = SPU_CTRL & ~0x0030;
    DMA_BARRIER();
}

// The reverb unit reads sound RAM at any time, and these reads raise IRQ9. With all of its registers at 0
// and the work area at the end of sound RAM, it only reads there.
static __attribute__((unused)) void spu_park_reverb(void) {
    for (int i = 0; i < 32; i++) ((volatile uint16_t *)SPU_REVERB)[i] = 0;
    SPU_REVERB_ADDR = 0xffff;
}

// A silent voice reads its sample as well, and raises IRQ9 with it. This puts all 24 voices on a silent block at
// `address` that loops, with a pitch of 0, and keys them off. Only a key-on takes a voice away from where it reads.
// It writes 64 bytes of sound RAM and needs the SPU on and DMA4 enabled in DPCR.
static __attribute__((unused)) void spu_park_voices(uint32_t address) {
    static uint16_t block[32] __attribute__((aligned(4)));
    for (int i = 0; i < 32; i++) block[i] = (i & 7) ? 0 : 0x0700;
    spu_dma_write(address, block, sizeof(block));
    for (int i = 0; i < 24; i++) {
        SPU_VOICES[i].adsrLo = 0;
        SPU_VOICES[i].adsrHi = 0;
        SPU_VOICES[i].sampleRate = 0;
        SPU_VOICES[i].sampleStartAddr = address >> 3;
    }
    SPU_KEY_ON_LOW = 0xffff;
    SPU_KEY_ON_HIGH = 0xff;
    // A key-off right after the key-on is lost.
    lines(12);
    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xffff;
    lines(72);
}

// Silent, with `voice` ready to play a constant from a block at `sample` into a reverb unit that runs as a tape: with
// all other volumes 0, [mLSAME] gets the left input unchanged, one halfword for each 22.05kHz step from `base` on, a
// value for SPU_REVERB_ADDR. Everything else is written just ahead of it. `sends` is for the reverb send bits.
static __attribute__((unused)) void spu_start_tape(int voice, unsigned pitch, uint16_t sends, uint32_t sample,
                                                   uint16_t base) {
    static uint16_t block[32] __attribute__((aligned(4)));
    volatile uint16_t *registers = (volatile uint16_t *)SPU_REVERB;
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
    SPU_REVERB_EN_LOW = sends;
    SPU_REVERB_EN_HIGH = 0;
    SPU_RAM_DTC = 4;
    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xffff;
    for (int i = 0; i < 24; i++) SPU_VOICES[i].sampleRate = 0;
    for (int i = 0; i < 32; i++) block[i] = (i & 7) ? 0x4444 : 0x0701;
    spu_dma_write(sample, block, sizeof(block));
    for (int i = 0; i < 32; i++) registers[i] = i < 10 || i >= 30 ? 0 : 1;
    registers[2] = 0x7fff;   // vIIR
    registers[10] = 0;       // mLSAME
    registers[30] = 0x7fff;  // vLIN
    SPU_VOICES[voice].volumeLeft = 0x3fff;
    SPU_VOICES[voice].volumeRight = 0x3fff;
    SPU_VOICES[voice].sampleRate = pitch;
    SPU_VOICES[voice].sampleStartAddr = sample >> 3;
    SPU_VOICES[voice].sampleRepeatAddr = sample >> 3;
    SPU_VOICES[voice].adsrLo = 0x000f;
    SPU_VOICES[voice].adsrHi = 0x0000;
    lines(1500);
    SPU_REVERB_ADDR = base;
    SPU_CTRL = 0xc080;
    lines(6000);
}

// Xorshift. The state must not be 0.
static __attribute__((unused)) uint32_t spu_random(uint32_t *state) {
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}
