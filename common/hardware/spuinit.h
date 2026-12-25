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

#include "common/hardware/dma.h"
#include "common/hardware/hwregs.h"
#include "common/hardware/spu.h"

// psyqo turns CD audio on when the program starts, and defines this. A program
// without psyqo does not have it, and its address is 0.
#ifdef __cplusplus
extern "C" {
#endif
extern const uint8_t psyqoKeepsCDAudio[] __attribute__((weak));
#ifdef __cplusplus
}
#endif

// SPUCNT bit 0, CD audio enable, as whatever resets the SPU has to leave it: as
// it is with psyqo, and off without.
static inline uint16_t spuCDAudio(void) { return psyqoKeepsCDAudio ? SPU_CTRL & 1 : 0; }

// Puts the SPU in a known state: DMA channel 4 enabled, main volume set to
// `masterVolume`, every voice keyed off, pitch modulation, noise and reverb
// off, external input muted, then the SPU enabled with its voices still muted.
// CD audio is muted as well, except with psyqo, which goes on playing it.
static inline void spuInit(uint16_t masterVolume) {
    DPCR |= 0x000b0000;
    SPU_VOL_MAIN_LEFT = masterVolume;
    SPU_VOL_MAIN_RIGHT = masterVolume;
    const uint16_t cdAudio = spuCDAudio();
    SPU_CTRL = cdAudio;
    SPU_KEY_ON_LOW = 0;
    SPU_KEY_ON_HIGH = 0;
    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xffff;
    SPU_RAM_DTC = 4;
    if (!psyqoKeepsCDAudio) {
        SPU_VOL_CD_LEFT = 0;
        SPU_VOL_CD_RIGHT = 0;
    }
    SPU_PITCH_MOD_LOW = 0;
    SPU_PITCH_MOD_HIGH = 0;
    SPU_NOISE_EN_LOW = 0;
    SPU_NOISE_EN_HIGH = 0;
    SPU_REVERB_EN_LOW = 0;
    SPU_REVERB_EN_HIGH = 0;
    SPU_VOL_EXT_LEFT = 0;
    SPU_VOL_EXT_RIGHT = 0;
    SPU_CTRL = 0x8000 | cdAudio;
}

// Waits until the SPU has taken what was written to the key-on and key-off
// registers. It looks at them once every two samples, 1536 CPU cycles, and of
// two writes to the same register before that, only the last one counts.
static inline void spuWaitKeys(void) {
    for (unsigned c = 0; c < 1024; c++) __asm__ volatile("nop\nnop\n");
}

// Silences a voice and points it at sound RAM address 0.
static inline void spuResetVoice(unsigned voiceID) {
    SPU_VOICES[voiceID].volumeLeft = 0;
    SPU_VOICES[voiceID].volumeRight = 0;
    SPU_VOICES[voiceID].sampleRate = 0;
    SPU_VOICES[voiceID].sampleStartAddr = 0;
    SPU_VOICES[voiceID].adsrLo = 0x000f;
    SPU_VOICES[voiceID].currentVolume = 0;
    SPU_VOICES[voiceID].sampleRepeatAddr = 0;
    SPU_VOICES[voiceID].adsrHi = 0x0000;
}
