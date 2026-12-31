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

#include "players/xmplayer/xmplayer.h"

#include <stddef.h>
#include <stdint.h>

#include "common/hardware/dma.h"
#include "common/hardware/spu.h"
#include "common/hardware/spuinit.h"
#include "common/hardware/spuupload.h"

// Written from the XM format document and checked against reference renders of the same songs.

_Static_assert(sizeof(struct XMSongHeader) == 72, "song header");
_Static_assert(sizeof(struct XMReverb) == 72, "reverb record");
_Static_assert(sizeof(struct XMInstrument) == 208, "instrument record");
_Static_assert(sizeof(struct XMSample) == 32, "sample record");

#define SPU_BASE 0x1010

struct XMChannel {
    const struct XMInstrument* instrument;
    const struct XMSample* sample;
    int32_t period;        // FT2 period units
    int32_t targetPeriod;  // tone portamento
    int32_t outPeriod;     // period with vibrato and arpeggio, for this tick
    int16_t realNote;      // 0-based note including the sample's relative note
    uint8_t note;          // last note, 1..96
    uint8_t volume;        // 0..64
    int16_t outVolume;     // volume with tremolo, for this tick
    uint8_t pan;           // 0..255
    uint8_t keyOn;
    uint16_t volEnvTick, panEnvTick;
    int32_t fadeVolume;  // 32768 down to 0 after a key off
    uint16_t autoVibPos, autoVibRamp;
    uint8_t vibPos, vibSpeed, vibDepth, vibWave;
    uint8_t tremPos, tremSpeed, tremDepth, tremWave;
    uint8_t tremorPos, tremorMute;
    // effect memories
    uint8_t portaUp, portaDown, portaSpeed, volSlide, finePortaUp, finePortaDown, fineVolUp, fineVolDown;
    uint8_t globalSlide, panSlide, retrig, tremor, offset, xfinePortaUp, xfinePortaDown;
    // this row's cell
    uint8_t cellNote, cellInstrument, cellVolume, cellEffect, cellParam, cellExt;
    uint16_t cellExtParam;
    // version 2: left and right levels instead of panning, while levelMode is set
    uint8_t levelMode, levelLeft, levelRight;
    uint32_t startAddress;  // SPU address of the next key on
};

static struct XMChannel s_channels[24];
static const uint8_t* s_song;
static const struct XMSongHeader* s_header;
static const uint16_t* s_ptPeriods;  // NULL for FastTracker 2 Amiga periods
static const uint8_t* s_orders;
static const struct XMPatternEntry* s_patterns;
static const struct XMInstrument* s_instruments;
static const struct XMSample* s_samples;
static const uint8_t* s_rowPointer;
static unsigned s_rows;
static unsigned s_patternDelay, s_inDelay;
static int s_jumpOrder, s_breakRow;
static unsigned s_loopRow, s_loopCount;
static const uint8_t* s_loopPointer;
static uint32_t s_keyOn, s_keyOff;
// a key off that came after a key on in the same poll, written on the next one
static uint32_t s_keyOffNext;
static uint32_t s_reverbMask, s_noiseMask, s_pmodMask, s_writtenMasks[3];
static uint16_t s_spuCtrl, s_writtenCtrl;
static uint32_t s_spuBase = SPU_BASE;
// the SPU belongs to someone else: only the voices below XM_Channels are written
static unsigned s_shared;
static uint32_t s_tickRate;
static uint16_t s_pendingVol[24][2];
static uint32_t s_masterVolume = 16384;
static uint16_t s_exp2[768];    // 2^(i/768) in Q15
static uint16_t s_panLaw[257];  // i/256 in Q15: linear panning, as the reference renders measure

unsigned XM_Channels;
unsigned XM_SongLength;
unsigned XM_CurrentOrder;
unsigned XM_CurrentPattern;
unsigned XM_CurrentRow;
unsigned XM_Speed;
unsigned XM_Tick;
unsigned XM_BPM;
unsigned XM_GlobalVolume;
uint32_t XM_hblanks;

static const uint8_t s_sine[32] = {
    0x00, 0x18, 0x31, 0x4a, 0x61, 0x78, 0x8d, 0xa1, 0xb4, 0xc5, 0xd4, 0xe0, 0xeb, 0xf4, 0xfa, 0xfd,
    0xff, 0xfd, 0xfa, 0xf4, 0xeb, 0xe0, 0xd4, 0xc5, 0xb4, 0xa1, 0x8d, 0x78, 0x61, 0x4a, 0x31, 0x18,
};

static void initTables(void) {
    if (s_exp2[0]) return;
    // 2^(1/768) in Q30, iterated in Q30 so the rounding error stays far below a Q15 step.
    uint32_t v = 1u << 30;
    for (unsigned i = 0; i < 768; i++) {
        s_exp2[i] = v >> 15;
        v = ((uint64_t)v * 1074711351u) >> 30;
    }
    for (unsigned i = 0; i <= 256; i++) s_panLaw[i] = i << 7;
}

// SPU helpers

static void SPUUpload(uint32_t spuAddr, const uint8_t* data, uint32_t size) { spuUploadRAM(spuAddr, data, size); }

static uint32_t s_hblankStep, s_hblankFraction;

static void advanceHblanks(void) {
    s_hblankFraction += s_hblankStep;
    XM_hblanks = s_hblankFraction >> 16;
    s_hblankFraction &= 0xffff;
}

static void setBPM(unsigned bpm) {
    XM_BPM = bpm;
    uint32_t status = GPU_STATUS;
    int isPalConsole = *((const char*)0xbfc7ff52) == 'E';
    int isPal = (status & 0x00100000) != 0;
    uint32_t base;
    if (isPal && isPalConsole) {
        base = 39062;
    } else if (isPal && !isPalConsole) {
        base = 39422;
    } else if (!isPal && isPalConsole) {
        base = 38977;
    } else {
        base = 39336;
    }
    // Q16, so the fraction is carried from tick to tick instead of truncated: a whole number of
    // hblanks per tick runs up to 0.3% fast.
    if (s_tickRate) {
        // base is the hblank rate times 5 / 2, and the tick rate scales with bpm / initial bpm, so
        // the step is base * 2 * 2^32 / (5 * rate), a 64 by 32 bit division done by hand
        unsigned b0 = s_header->bpm;
        uint32_t rate = (s_tickRate / b0) * bpm + (s_tickRate % b0) * bpm / b0;
        uint32_t hi = base << 1, lo = 0, d = 5 * rate, q = 0xffff0000;
        // a tick of 65536 hblanks or more (a rate under about 0.24 Hz) does not fit the Q16 step
        // and is clamped to 65535, which also keeps the fraction from carrying out of 32 bits
        if (hi < d) {
            q = 0;
            for (unsigned i = 0; i < 32; i++) {
                uint32_t carry = hi >> 31;
                hi = (hi << 1) | (lo >> 31);
                lo <<= 1;
                q <<= 1;
                if (carry || hi >= d) {
                    hi -= d;
                    q |= 1;
                }
            }
        }
        s_hblankStep = q > 0xffff0000 ? 0xffff0000 : q;
    } else {
        s_hblankStep = (base << 16) / bpm;
    }
    s_hblankFraction = 0;
    advanceHblanks();
}

// Pitch math. Periods are FT2's: linear periods are 64 per semitone, 7680 - note * 64 - finetune / 2;
// Amiga periods are 1712 for C-4, the ProTracker periods times 4.

static int linear(void) { return s_header->flags & 1; }

// Amiga periods for octave 3 (notes 37-48), one row per finetune -8..7: the ProTracker table times 4,
// as the reference renders it. Other octaves halve (rounding down) or double it, and an XM finetune
// between two rows takes their mean.
static const uint16_t c_amiga[16][12] = {
    {3628, 3424, 3232, 3048, 2880, 2712, 2560, 2416, 2280, 2152, 2032, 1920},
    {3600, 3400, 3208, 3028, 2860, 2700, 2544, 2404, 2268, 2140, 2020, 1908},
    {3576, 3376, 3184, 3008, 2836, 2680, 2528, 2388, 2252, 2128, 2008, 1896},
    {3548, 3352, 3164, 2984, 2816, 2660, 2512, 2368, 2236, 2112, 1992, 1880},
    {3524, 3328, 3140, 2964, 2796, 2640, 2492, 2352, 2220, 2096, 1976, 1868},
    {3500, 3304, 3116, 2944, 2776, 2620, 2476, 2336, 2204, 2080, 1964, 1852},
    {3472, 3280, 3096, 2920, 2756, 2604, 2456, 2320, 2188, 2064, 1948, 1840},
    {3448, 3256, 3072, 2900, 2736, 2584, 2440, 2300, 2172, 2052, 1936, 1828},
    {3424, 3232, 3048, 2880, 2712, 2560, 2416, 2280, 2152, 2032, 1920, 1812},
    {3400, 3208, 3028, 2860, 2700, 2544, 2404, 2268, 2140, 2020, 1908, 1800},
    {3376, 3184, 3008, 2836, 2680, 2528, 2388, 2252, 2128, 2008, 1896, 1788},
    {3352, 3164, 2984, 2816, 2660, 2512, 2368, 2236, 2112, 1992, 1880, 1772},
    {3328, 3140, 2964, 2796, 2640, 2492, 2352, 2220, 2096, 1976, 1868, 1760},
    {3304, 3116, 2944, 2776, 2620, 2476, 2336, 2204, 2080, 1964, 1852, 1748},
    {3280, 3096, 2920, 2756, 2604, 2456, 2320, 2188, 2064, 1948, 1840, 1736},
    {3256, 3072, 2900, 2736, 2584, 2440, 2300, 2172, 2052, 1936, 1828, 1724},
};

// ProTracker period limits, times 4. Only applied with a ProTracker period table.
static int32_t limitPeriod(int32_t period) {
    if (!s_ptPeriods) return period;
    return period < 113 * 4 ? 113 * 4 : period > 856 * 4 ? 856 * 4 : period;
}

// One entry of the song's ProTracker table, any note: outside C-1..B-3 halves or doubles the nearest
// octave, twice the period like notePeriod's working value.
static uint32_t ptEntry(unsigned row, int index) {
    int shift = 0;
    while (index < 0) index += 12, shift--;
    while (index > 35) index -= 12, shift++;
    uint32_t p = (uint32_t)s_ptPeriods[row * 36 + index] * 2;
    if (shift > 0) return shift > 15 ? 0 : p >> shift;
    return shift < -8 ? 0x3fffffff : p << -shift;
}

static int32_t notePeriod(int realNote, int finetune) {
    if (linear()) return 7680 - realNote * 64 - finetune / 2;
    if (s_ptPeriods) {
        int index = realNote - 36;  // C-1, the first note of the table, is the Amiga table's octave 3
        unsigned k = (unsigned)(finetune + 128) >> 3;
        unsigned row = k >> 1;
        uint32_t p = ptEntry(row, index);
        if (k & 1) p = (p + (row < 15 ? ptEntry(row + 1, index) : ptEntry(8, index + 1))) / 2;
        return limitPeriod((int32_t)(p >> 1));
    }
    int octave = realNote >= 0 ? realNote / 12 : -((-realNote + 11) / 12);
    unsigned n = realNote - octave * 12;
    unsigned k = (unsigned)(finetune + 128) >> 3;  // half-rows, 0..31
    unsigned row = k >> 1;
    uint32_t p = c_amiga[row][n] * 2;  // twice the period, so a mean of two rows stays exact
    if (k & 1) {
        if (row < 15) {
            p = c_amiga[row][n] + c_amiga[row + 1][n];
        } else if (n < 11) {
            p = c_amiga[15][n] + c_amiga[8][n + 1];  // past +7 is the next note at finetune 0
        } else {
            p = c_amiga[15][11] * 2;  // B at the last half-row does not reach into the next octave
        }
    }
    if (octave >= 3) return (int32_t)(octave - 3 > 14 ? 1 : p >> (octave - 2));
    return octave < -4 ? 0x7fffffff : (int32_t)((p << (3 - octave)) >> 1);
}

static uint16_t periodToPitch(int32_t period, unsigned rateShift) {
    uint32_t pitch;
    if (period < 1) period = 1;
    if (linear()) {
        // 8363 * 2^((4608 - period) / 768) Hz, times 4096 / 44100
        int32_t x = 4608 - period;
        int32_t octave = x >= 0 ? x / 768 : -((-x + 767) / 768);
        uint32_t scaled = 49708u * s_exp2[x - octave * 768];  // 776.68 * 2^(frac / 768), Q21
        octave -= rateShift;
        if (octave > 6) return 0x3fff;
        int shift = 21 - octave;  // rounded: truncating 776.7 to 776 plays C-4 0.1% flat
        if (shift > 31) return 0;
        pitch = ((scaled >> (shift - 1)) + 1) >> 1;
    } else {
        // 8363 * 1712 / period Hz, times 4096 / 44100
        if (rateShift > 20) return 0;  // 1329803 >> 21 is already 0
        pitch = ((1329803u >> rateShift) + (uint32_t)period / 2) / (uint32_t)period;
    }
    return pitch > 0x3fff ? 0x3fff : pitch;
}

static int32_t arpeggioPeriod(struct XMChannel* ch, unsigned semitones) {
    if (linear()) return ch->period - semitones * 64;
    return notePeriod(ch->realNote + semitones, ch->sample ? ch->sample->finetune : 0);
}

// Envelopes

static unsigned envelopeValue(const uint16_t (*points)[2], const struct XMEnvelope* env, unsigned tick) {
    unsigned i = 0;
    while ((i + 1) < env->count && points[i + 1][0] <= tick) i++;
    if ((i + 1) >= env->count || points[i + 1][0] == points[i][0]) return points[i][1];
    int32_t t0 = points[i][0], t1 = points[i + 1][0];
    int32_t v0 = points[i][1], v1 = points[i + 1][1];
    return v0 + (v1 - v0) * ((int32_t)tick - t0) / (t1 - t0);
}

static uint16_t envelopeAdvance(const uint16_t (*points)[2], const struct XMEnvelope* env, uint16_t tick, int keyOn) {
    if ((env->flags & 2) && keyOn && tick == points[env->sustain][0]) return tick;
    tick++;
    if ((env->flags & 4) && tick >= points[env->loopEnd][0]) tick = points[env->loopStart][0];
    return tick;
}

// A sample's flags; bits 2 to 5 only exist in version 2.
static unsigned sampleFlags(const struct XMSample* s) { return s_header->version >= 2 ? s->flags : s->flags & 3; }

static void keyOff(struct XMChannel* ch) {
    ch->keyOn = 0;
    if (ch->sample && (sampleFlags(ch->sample) & 4)) {
        s_keyOff |= 1u << (ch - s_channels);
        return;
    }
    if (!ch->instrument || !(ch->instrument->vol.flags & 1)) ch->volume = 0;
}

// Version 2 per-sample voice setup: the ADSR registers and the reverb, noise and pitch modulation
// bits, for a key on of this sample on this voice.
static void voiceSetup(const struct XMSample* s, unsigned voice) {
    uint32_t bit = 1u << voice;
    unsigned flags = sampleFlags(s);
    int hw = flags & 4;
    SPU_VOICES[voice].adsrLo = hw ? s->adsr & 0xffff : 0x000f;
    SPU_VOICES[voice].adsrHi = hw ? s->adsr >> 16 : 0x0000;
    s_reverbMask = (flags & 8) ? s_reverbMask | bit : s_reverbMask & ~bit;
    s_noiseMask = (flags & 16) ? s_noiseMask | bit : s_noiseMask & ~bit;
    s_pmodMask = (flags & 32) && voice ? s_pmodMask | bit : s_pmodMask & ~bit;
    s_keyOff &= ~bit;
}

static void writeMasks(void) {
    if (s_shared) return;
    if (s_writtenMasks[0] != s_reverbMask) {
        SPU_REVERB_EN_LOW = s_reverbMask;
        SPU_REVERB_EN_HIGH = s_reverbMask >> 16;
        s_writtenMasks[0] = s_reverbMask;
    }
    if (s_writtenMasks[1] != s_noiseMask) {
        SPU_NOISE_EN_LOW = s_noiseMask;
        SPU_NOISE_EN_HIGH = s_noiseMask >> 16;
        s_writtenMasks[1] = s_noiseMask;
    }
    if (s_writtenMasks[2] != s_pmodMask) {
        SPU_PITCH_MOD_LOW = s_pmodMask;
        SPU_PITCH_MOD_HIGH = s_pmodMask >> 16;
        s_writtenMasks[2] = s_pmodMask;
    }
    if (s_writtenCtrl != s_spuCtrl) {
        SPU_CTRL = s_spuCtrl | spuCDAudio();
        s_writtenCtrl = s_spuCtrl;
    }
}

// Effects

static void volumeSlide(struct XMChannel* ch, uint8_t param) {
    int v = ch->volume;
    if (param & 0xf0) {
        v += param >> 4;
    } else {
        v -= param & 0x0f;
    }
    ch->volume = v < 0 ? 0 : v > 64 ? 64 : v;
}

static void tonePortamento(struct XMChannel* ch) {
    int32_t step = ch->portaSpeed * 4;
    if (ch->period < ch->targetPeriod) {
        ch->period += step;
        if (ch->period > ch->targetPeriod) ch->period = ch->targetPeriod;
    } else if (ch->period > ch->targetPeriod) {
        ch->period -= step;
        if (ch->period < ch->targetPeriod) ch->period = ch->targetPeriod;
    }
}

static int waveform(uint8_t wave, uint8_t pos) {
    int v;
    switch (wave & 3) {
        case 1:
            v = 255 - (pos & 31) * 8;
            v = (pos & 32) ? -v : v;
            return -v;
        case 2:
            return (pos & 32) ? -255 : 255;
        default:
            v = s_sine[pos & 31];
            return (pos & 32) ? -v : v;
    }
}

static void vibrato(struct XMChannel* ch) {
    ch->outPeriod = ch->period + ((waveform(ch->vibWave, ch->vibPos) * ch->vibDepth) >> 5);
    ch->vibPos = (ch->vibPos + ch->vibSpeed) & 63;
}

static void tremolo(struct XMChannel* ch) {
    int v = ch->volume + ((waveform(ch->tremWave, ch->tremPos) * ch->tremDepth) >> 6);
    ch->outVolume = v < 0 ? 0 : v > 64 ? 64 : v;
    ch->tremPos = (ch->tremPos + ch->tremSpeed) & 63;
}

// Rxy, multi retrig. Not implemented: this is the hook it plugs into, called on every tick of a row
// carrying R. The render comparison for it is xmplayer/tests/retrig, which fails until this is written.
static void multiRetrig(struct XMChannel* ch, unsigned voice) {
    (void)ch;
    (void)voice;
}

static void triggerNote(struct XMChannel* ch, unsigned voice, unsigned offset) {
    const struct XMSample* s = ch->sample;
    if (!s || !s->spuLength) return;
    uint32_t pos = offset >> s->rateShift;
    uint32_t index;
    if ((s->flags & 1) && pos >= s->loopStart) {
        // the converter keeps nothing past the loop end, so offsets beyond it wrap into the loop
        index = s->loopStart + (pos - s->loopStart) % s->loopLength + s->pad;
    } else if (pos >= s->length) {
        // past the end of a one-shot sample: start on its trailing silent block
        index = (s->spuLength / 16 - 1) * 28;
    } else {
        index = pos + s->pad;
    }
    ch->startAddress = s_spuBase + s->spuOffset + (index / 28) * 16;
    SPU_VOICES[voice].sampleStartAddr = ch->startAddress >> 3;
    if (s->flags & 1) {
        // An offset can start the voice past the block that sets the repeat address, and a key on leaves the
        // last sample's there. The converter pads up to a block, or moves the loop to the next one.
        uint32_t loop = (s->loopStart + s->pad + 27) / 28 * 16;
        SPU_VOICES[voice].sampleRepeatAddr = (s_spuBase + s->spuOffset + loop) >> 3;
    }
    voiceSetup(s, voice);
    s_keyOn |= 1u << voice;
}

static void resetInstrument(struct XMChannel* ch) {
    if (ch->sample) {
        ch->volume = ch->sample->volume;
        ch->pan = ch->sample->pan;
    }
    ch->keyOn = 1;
    ch->fadeVolume = 32768;
    ch->volEnvTick = ch->panEnvTick = 0;
    ch->autoVibPos = ch->autoVibRamp = 0;
    ch->tremorPos = ch->tremorMute = 0;
}

static void readCell(struct XMChannel* ch) {
    ch->cellNote = ch->cellInstrument = ch->cellVolume = ch->cellEffect = ch->cellParam = 0;
    ch->cellExt = ch->cellExtParam = 0;
    // an order pointing past the pattern table plays as an empty pattern
    if (!s_rowPointer) return;
    const uint8_t* p = s_rowPointer;
    uint8_t b = *p++;
    if (b & 0x80) {
        if (b & 1) ch->cellNote = *p++;
        if (b & 2) ch->cellInstrument = *p++;
        if (b & 4) ch->cellVolume = *p++;
        if (b & 8) ch->cellEffect = *p++;
        if (b & 16) ch->cellParam = *p++;
        if (b & 32) {
            ch->cellExt = p[0];
            ch->cellExtParam = p[1] | (p[2] << 8);
            p += 3;
        }
    } else {
        ch->cellNote = b;
        ch->cellInstrument = *p++;
        ch->cellVolume = *p++;
        ch->cellEffect = *p++;
        ch->cellParam = *p++;
    }
    s_rowPointer = p;
}

static const uint8_t* rowAt(unsigned pattern, unsigned row) {
    const uint8_t* p = s_song + s_patterns[pattern].offset;
    for (unsigned r = 0; r < row; r++) {
        for (unsigned c = 0; c < XM_Channels; c++) {
            uint8_t b = *p++;
            if (b & 0x80) {
                p += (b & 1) + ((b >> 1) & 1) + ((b >> 2) & 1) + ((b >> 3) & 1) + ((b >> 4) & 1) + ((b & 32) ? 3 : 0);
            } else {
                p += 4;
            }
        }
    }
    return p;
}

static void setPosition(unsigned order, unsigned row) {
    if (order >= XM_SongLength) order = s_header->restart;
    XM_CurrentOrder = order;
    XM_CurrentPattern = s_orders[order];
    s_rows = XM_CurrentPattern < s_header->numPatterns ? s_patterns[XM_CurrentPattern].rows : 64;
    if (row >= s_rows) row = 0;
    XM_CurrentRow = row;
    s_rowPointer = XM_CurrentPattern < s_header->numPatterns ? rowAt(XM_CurrentPattern, row) : NULL;
}

// Note, instrument and volume column handling, at the tick the note plays (0, or the ED delay).
static void startRow(struct XMChannel* ch, unsigned voice) {
    unsigned note = ch->cellNote, instrument = ch->cellInstrument;
    int porta = ch->cellEffect == 3 || ch->cellEffect == 5 || (ch->cellVolume >> 4) == 0xf;
    if (instrument && instrument <= s_header->numInstruments) ch->instrument = &s_instruments[instrument - 1];
    if (note == 97) {
        keyOff(ch);
    } else if (note && ch->instrument) {
        uint8_t si = ch->instrument->keymap[note - 1];
        const struct XMSample* s = si < s_header->numSamples ? &s_samples[si] : NULL;
        if (s) {
            int realNote = (int)note - 1 + s->relnote;
            if (realNote >= 0 && realNote < 119) {
                int32_t period = notePeriod(realNote, s->finetune);
                if (porta && ch->sample) {
                    ch->targetPeriod = period;
                } else {
                    ch->sample = s;
                    ch->note = note;
                    ch->realNote = realNote;
                    ch->period = ch->targetPeriod = period;
                    if (!(ch->vibWave & 4)) ch->vibPos = 0;
                    if (!(ch->tremWave & 4)) ch->tremPos = 0;
                    unsigned offset = 0;
                    if (ch->cellEffect == 9) {
                        if (ch->cellParam) ch->offset = ch->cellParam;
                        offset = ch->offset << 8;
                    }
                    triggerNote(ch, voice, offset);
                }
            }
        }
    }
    if (instrument && note != 97) resetInstrument(ch);
    uint8_t v = ch->cellVolume;
    switch (v >> 4) {
        case 1:
        case 2:
        case 3:
        case 4:
            ch->volume = v - 0x10;
            break;
        case 5:
            if (v <= 0x50) ch->volume = 64;
            break;
        case 8:
            volumeSlide(ch, v & 15);
            break;
        case 9:
            volumeSlide(ch, (v & 15) << 4);
            break;
        case 10:
            ch->vibSpeed = v & 15;
            break;
        case 11:
            if (v & 15) ch->vibDepth = v & 15;
            break;
        case 12:
            ch->pan = (v & 15) << 4;
            ch->levelMode = 0;
            break;
        case 15:
            if (v & 15) ch->portaSpeed = (v & 15) << 4;
            break;
    }
}

// Version 2 extended effects, on the row's first tick.
static void extEffect(struct XMChannel* ch) {
    uint16_t p = ch->cellExtParam;
    switch (ch->cellExt) {
        case 1:
            ch->levelLeft = p & 0xff;
            ch->levelRight = p >> 8;
            ch->levelMode = 1;
            break;
        case 2:
            s_spuCtrl = (s_spuCtrl & ~0x3f00) | ((p & 63) << 8);
            break;
    }
}

static void rowEffects(struct XMChannel* ch, unsigned voice) {
    uint8_t p = ch->cellParam, x = p >> 4, y = p & 15;
    switch (ch->cellEffect) {
        case 1:
            if (p) ch->portaUp = p;
            break;
        case 2:
            if (p) ch->portaDown = p;
            break;
        case 3:
            if (p) ch->portaSpeed = p;
            break;
        case 4:
            if (x) ch->vibSpeed = x;
            if (y) ch->vibDepth = y;
            break;
        case 5:
        case 6:
        case 10:
            if (p) ch->volSlide = p;
            break;
        case 7:
            if (x) ch->tremSpeed = x;
            if (y) ch->tremDepth = y;
            break;
        case 8:
            ch->pan = p;
            ch->levelMode = 0;
            break;
        case 11:
            s_jumpOrder = p;
            s_breakRow = s_breakRow < 0 ? 0 : s_breakRow;
            break;
        case 12:
            ch->volume = p > 64 ? 64 : p;
            break;
        case 13:
            s_breakRow = x * 10 + y;
            if (s_jumpOrder < 0) s_jumpOrder = XM_CurrentOrder + 1;
            break;
        case 14:
            switch (x) {
                case 1:
                    if (y) ch->finePortaUp = y;
                    ch->period = limitPeriod(ch->period - ch->finePortaUp * 4);
                    break;
                case 2:
                    if (y) ch->finePortaDown = y;
                    ch->period = limitPeriod(ch->period + ch->finePortaDown * 4);
                    break;
                case 4:
                    ch->vibWave = y;
                    break;
                case 6:
                    if (y == 0) {
                        s_loopRow = XM_CurrentRow;
                    } else if (s_loopCount == 0) {
                        s_loopCount = y;
                        s_breakRow = s_loopRow;
                        s_jumpOrder = XM_CurrentOrder;
                    } else if (--s_loopCount) {
                        s_breakRow = s_loopRow;
                        s_jumpOrder = XM_CurrentOrder;
                    }
                    break;
                case 7:
                    ch->tremWave = y;
                    break;
                case 10:
                    if (y) ch->fineVolUp = y;
                    volumeSlide(ch, ch->fineVolUp << 4);
                    break;
                case 11:
                    if (y) ch->fineVolDown = y;
                    volumeSlide(ch, ch->fineVolDown);
                    break;
                case 12:
                    if (y == 0) ch->volume = 0;
                    break;
                case 14:
                    if (!s_inDelay) s_patternDelay = y;
                    break;
            }
            break;
        case 15:
            if (p == 0) break;
            if (p < 32) {
                XM_Speed = p;
            } else {
                setBPM(p);
            }
            break;
        case 16:
            XM_GlobalVolume = p > 64 ? 64 : p;
            break;
        case 17:
            if (p) ch->globalSlide = p;
            break;
        case 20:
            if (p == 0) keyOff(ch);
            break;
        case 21:
            if (ch->instrument) ch->volEnvTick = ch->panEnvTick = p;
            break;
        case 25:
            if (p) ch->panSlide = p;
            break;
        case 27:
            if (p) ch->retrig = p;
            multiRetrig(ch, voice);
            break;
        case 29:
            if (p) ch->tremor = p;
            break;
        case 33:
            if (x == 1) {
                if (y) ch->xfinePortaUp = y;
                ch->period -= ch->xfinePortaUp;
            } else if (x == 2) {
                if (y) ch->xfinePortaDown = y;
                ch->period += ch->xfinePortaDown;
            }
            break;
    }
}

static void tickEffects(struct XMChannel* ch, unsigned voice) {
    uint8_t p = ch->cellParam, x = p >> 4, y = p & 15;
    uint8_t v = ch->cellVolume;
    switch (v >> 4) {
        case 6:
            volumeSlide(ch, v & 15);
            break;
        case 7:
            volumeSlide(ch, (v & 15) << 4);
            break;
        case 11:
            vibrato(ch);
            break;
        case 13: {
            int pan = ch->pan - (v & 15);
            ch->pan = pan < 0 ? 0 : pan;
            break;
        }
        case 14: {
            int pan = ch->pan + (v & 15);
            ch->pan = pan > 255 ? 255 : pan;
            break;
        }
        case 15:
            tonePortamento(ch);
            break;
    }
    switch (ch->cellEffect) {
        case 0:
            if (p == 0) break;
            // FT2 plays the low nibble on the tick after the base note, then the high nibble.
            switch (XM_Tick % 3) {
                case 1:
                    ch->outPeriod = arpeggioPeriod(ch, y);
                    break;
                case 2:
                    ch->outPeriod = arpeggioPeriod(ch, x);
                    break;
            }
            break;
        case 1:
            ch->period -= ch->portaUp * 4;
            if (ch->period < 1) ch->period = 1;
            ch->period = limitPeriod(ch->period);
            break;
        case 2:
            ch->period += ch->portaDown * 4;
            if (ch->period > 32000) ch->period = 32000;
            ch->period = limitPeriod(ch->period);
            break;
        case 3:
            tonePortamento(ch);
            break;
        case 4:
            vibrato(ch);
            break;
        case 5:
            tonePortamento(ch);
            volumeSlide(ch, ch->volSlide);
            break;
        case 6:
            vibrato(ch);
            volumeSlide(ch, ch->volSlide);
            break;
        case 7:
            tremolo(ch);
            break;
        case 10:
            volumeSlide(ch, ch->volSlide);
            break;
        case 14:
            switch (x) {
                case 9:
                    if (y && (XM_Tick % y) == 0) triggerNote(ch, voice, 0);
                    break;
                case 12:
                    if (XM_Tick == y) ch->volume = ch->outVolume = 0;
                    break;
            }
            break;
        case 17: {
            int g = XM_GlobalVolume;
            if (ch->globalSlide & 0xf0) {
                g += ch->globalSlide >> 4;
            } else {
                g -= ch->globalSlide & 15;
            }
            XM_GlobalVolume = g < 0 ? 0 : g > 64 ? 64 : g;
            break;
        }
        case 20:
            if (XM_Tick == p) keyOff(ch);
            break;
        case 25: {
            int pan = ch->pan;
            if (ch->panSlide & 0xf0) {
                pan += ch->panSlide >> 4;
            } else {
                pan -= ch->panSlide & 15;
            }
            ch->pan = pan < 0 ? 0 : pan > 255 ? 255 : pan;
            break;
        }
        case 27:
            multiRetrig(ch, voice);
            break;
        case 29: {
            unsigned on = (ch->tremor >> 4) + 1, off = (ch->tremor & 15) + 1;
            ch->tremorMute = (ch->tremorPos % (on + off)) >= on;
            if (ch->tremorMute) ch->outVolume = 0;
            ch->tremorPos++;
            break;
        }
    }
}

// Final volume, panning and pitch, once per tick.
static void updateVoice(struct XMChannel* ch, unsigned voice) {
    const struct XMInstrument* ins = ch->instrument;
    int32_t period = ch->outPeriod;
    unsigned envVol = 64, envPan = 32;
    if (ins) {
        if (ins->vol.flags & 1) {
            envVol = envelopeValue(ins->volPoints, &ins->vol, ch->volEnvTick);
            ch->volEnvTick = envelopeAdvance(ins->volPoints, &ins->vol, ch->volEnvTick, ch->keyOn);
            if (!ch->keyOn) {
                ch->fadeVolume -= ins->fadeout;
                if (ch->fadeVolume < 0) ch->fadeVolume = 0;
            }
        }
        if (ins->pan.flags & 1) {
            envPan = envelopeValue(ins->panPoints, &ins->pan, ch->panEnvTick);
            ch->panEnvTick = envelopeAdvance(ins->panPoints, &ins->pan, ch->panEnvTick, ch->keyOn);
        }
        if (ins->vibDepth && ins->vibRate) {
            // auto vibrato, ramped in over vibSweep ticks
            unsigned ramp = 256;
            if (ins->vibSweep) {
                if (ch->autoVibRamp < 256) ch->autoVibRamp += 256 / ins->vibSweep;
                ramp = ch->autoVibRamp > 256 ? 256 : ch->autoVibRamp;
            }
            uint8_t pos = ch->autoVibPos >> 2;
            int w = waveform(ins->vibType == 1 ? 2 : ins->vibType == 2 ? 1 : 0, pos);
            period -= (w * ins->vibDepth * (int)ramp) >> 16;
            ch->autoVibPos += ins->vibRate;
        }
    }
    uint32_t vol = ch->outVolume * envVol * XM_GlobalVolume;  // up to 2^18
    vol = (vol >> 6) * (ch->fadeVolume >> 3) >> 12;           // up to 4096
    uint32_t left, right;
    if (ch->levelMode) {
        left = (vol * ch->levelLeft) >> 6;  // up to 0x3fc0
        right = (vol * ch->levelRight) >> 6;
    } else {
        int pan = ch->pan;
        int dist = pan < 128 ? pan : 255 - pan;
        pan += ((int)envPan - 32) * (dist + (pan >= 128)) / 32;
        pan = pan < 0 ? 0 : pan > 255 ? 255 : pan;
        left = (vol * s_panLaw[256 - pan]) >> 13;  // up to 0x4000
        right = (vol * s_panLaw[pan]) >> 13;
    }
    if (left > 0x3fff) left = 0x3fff;
    if (right > 0x3fff) right = 0x3fff;
    left = (left * s_masterVolume) >> 16;
    right = (right * s_masterVolume) >> 16;
    if (s_keyOn & (1u << voice)) {
        // the old sample is still running on this voice (possibly muted); writing the new volume
        // before the key-on takes effect would let it sound for a sample, so XM_Poll writes it after
        s_pendingVol[voice][0] = left;
        s_pendingVol[voice][1] = right;
    } else {
        SPU_VOICES[voice].volumeLeft = left;
        SPU_VOICES[voice].volumeRight = right;
    }
    if (ch->sample) SPU_VOICES[voice].sampleRate = periodToPitch(period, ch->sample->rateShift);
}

unsigned XM_Check(const void* song) {
    const struct XMSongHeader* h = (const struct XMSongHeader*)song;
    if (h->magic[0] != 'P' || h->magic[1] != 'S' || h->magic[2] != 'X' || h->magic[3] != 'M') return 0;
    if (h->version < 1 || h->version > 2 || (h->version == 2 && h->headerSize < 72)) return 0;
    if (h->channels == 0 || h->channels > 24 || h->songLength == 0 || h->bpm == 0) return 0;
    return h->channels;
}

static unsigned loadSong(const void* song, const uint8_t* samples) {
    initTables();
    if (!s_shared) spuInit(0x3800);
    XM_Channels = XM_Check(song);
    if (!XM_Channels) return 0;
    s_song = (const uint8_t*)song;
    s_header = (const struct XMSongHeader*)song;
    s_ptPeriods = s_header->periodTableOffset ? (const uint16_t*)(s_song + s_header->periodTableOffset) : NULL;
    s_orders = s_song + s_header->ordersOffset;
    s_patterns = (const struct XMPatternEntry*)(s_song + s_header->patternsOffset);
    s_instruments = (const struct XMInstrument*)(s_song + s_header->instrumentsOffset);
    s_samples = (const struct XMSample*)(s_song + s_header->samplesOffset);
    XM_SongLength = s_header->songLength;
    if (samples && s_header->sampleBytes) SPUUpload(s_spuBase, samples, s_header->sampleBytes);
    const struct XMReverb* reverb = NULL;
    s_tickRate = 0;
    if (s_header->version >= 2) {
        s_tickRate = s_header->tickRate;
        if (s_header->reverbOffset) reverb = (const struct XMReverb*)(s_song + s_header->reverbOffset);
    }
    s_spuCtrl = 0xc000;
    if (s_shared) {
        // the reverb unit and SPU_CTRL are left as they are
    } else if (reverb) {
        static uint8_t zeroes[1024] __attribute__((aligned(4)));
        for (uint32_t a = reverb->base * 8; a < 0x80000; a += sizeof(zeroes)) SPUUpload(a, zeroes, sizeof(zeroes));
        volatile uint16_t* regs = (volatile uint16_t*)SPU_REVERB;
        for (unsigned i = 0; i < 32; i++) regs[i] = reverb->regs[i];
        SPU_REVERB_ADDR = reverb->base;
        SPU_REVERB_LEFT = reverb->volLeft;
        SPU_REVERB_RIGHT = reverb->volRight;
        s_spuCtrl |= 0x0080;
    } else {
        // the previous song's reverb may still be ringing in the work area
        SPU_REVERB_LEFT = 0;
        SPU_REVERB_RIGHT = 0;
    }
    s_keyOff = s_keyOffNext = s_reverbMask = s_noiseMask = s_pmodMask = 0;
    s_writtenMasks[0] = s_writtenMasks[1] = s_writtenMasks[2] = 0;
    for (unsigned i = 0; i < (s_shared ? XM_Channels : 24); i++) spuResetVoice(i);
    __builtin_memset(s_channels, 0, sizeof(s_channels));
    for (unsigned i = 0; i < XM_Channels; i++) {
        s_channels[i].pan = 128;
        s_channels[i].fadeVolume = 32768;
    }
    XM_Speed = s_header->speed;
    XM_Tick = 0;
    XM_GlobalVolume = 64;
    s_patternDelay = s_inDelay = 0;
    s_jumpOrder = s_breakRow = -1;
    s_loopRow = s_loopCount = 0;
    setBPM(s_header->bpm);
    setPosition(0, 0);
    if (!s_shared) SPU_CTRL = s_spuCtrl | spuCDAudio();
    s_writtenCtrl = s_spuCtrl;
    return XM_Channels;
}

unsigned XM_Load(const void* song, const uint8_t* samples) {
    s_shared = 0;
    s_spuBase = SPU_BASE;
    return loadSong(song, samples);
}

unsigned XM_LoadShared(const void* song, const uint8_t* samples, uint32_t spuAddress) {
    s_shared = 1;
    s_spuBase = spuAddress;
    return loadSong(song, samples);
}

void XM_Relocate(const void* song) {
    const intptr_t delta = (const uint8_t*)song - s_song;
#define MOVE(p) \
    if (p) p = (__typeof__(p))((const uint8_t*)(p) + delta)
    MOVE(s_header);
    MOVE(s_ptPeriods);
    MOVE(s_orders);
    MOVE(s_patterns);
    MOVE(s_instruments);
    MOVE(s_samples);
    MOVE(s_rowPointer);
    for (unsigned i = 0; i < 24; i++) {
        MOVE(s_channels[i].instrument);
        MOVE(s_channels[i].sample);
    }
#undef MOVE
    s_song = (const uint8_t*)song;
}

void XM_Poll(void) {
    s_keyOn = 0;
    s_keyOff = s_keyOffNext;
    s_keyOffNext = 0;
    advanceHblanks();
    const int newRow = XM_Tick == 0 && !s_inDelay;
    for (unsigned c = 0; c < XM_Channels; c++) {
        struct XMChannel* ch = &s_channels[c];
        if (newRow) {
            readCell(ch);
            unsigned delay = (ch->cellEffect == 14 && (ch->cellParam >> 4) == 13) ? (ch->cellParam & 15) : 0;
            if (!delay) startRow(ch, c);
            rowEffects(ch, c);
            if (ch->cellExt) extEffect(ch);
        } else {
            if (ch->cellEffect == 14 && ch->cellParam == (0xd0 | XM_Tick)) startRow(ch, c);
        }
        ch->outPeriod = ch->period;
        ch->outVolume = ch->volume;
        // tremor runs on ticks 1+ only; tick 0 keeps its last state unless the cell sets a volume
        if (newRow && ch->cellEffect == 29 && ch->tremorMute && !ch->cellNote && !ch->cellInstrument &&
            (ch->cellVolume < 0x10 || ch->cellVolume > 0x50)) {
            ch->outVolume = 0;
        }
        if (!newRow) {
            // slides move the base period and volume for this tick already; effects that offset them
            // (vibrato, tremolo, arpeggio, tremor, note cut) write the output values themselves
            ch->outPeriod = INT32_MIN;
            ch->outVolume = -1;
            tickEffects(ch, c);
            if (ch->outPeriod == INT32_MIN) ch->outPeriod = ch->period;
            if (ch->outVolume < 0) ch->outVolume = ch->volume;
        }
        updateVoice(ch, c);
    }
    writeMasks();
    s_keyOffNext = s_keyOff & s_keyOn;
    s_keyOff &= ~s_keyOn;
    // Only the halves with song voices in them: the program may have just keyed voices of its own.
    if (s_keyOff & 0xffff) SPU_KEY_OFF_LOW = s_keyOff;
    if (s_keyOff >> 16) SPU_KEY_OFF_HIGH = s_keyOff >> 16;
    if (s_keyOn) {
        if (s_keyOn & 0xffff) SPU_KEY_ON_LOW = s_keyOn;
        if (s_keyOn >> 16) SPU_KEY_ON_HIGH = s_keyOn >> 16;
        for (unsigned c = 0; c < XM_Channels; c++) {
            if (!(s_keyOn & (1u << c))) continue;
            SPU_VOICES[c].volumeLeft = s_pendingVol[c][0];
            SPU_VOICES[c].volumeRight = s_pendingVol[c][1];
        }
    }
    if (++XM_Tick < XM_Speed) return;
    XM_Tick = 0;
    if (s_patternDelay) {
        s_patternDelay--;
        s_inDelay = 1;
        return;
    }
    s_inDelay = 0;
    if (s_jumpOrder >= 0 || s_breakRow >= 0) {
        unsigned order = s_jumpOrder >= 0 ? (unsigned)s_jumpOrder : XM_CurrentOrder + 1;
        unsigned row = s_breakRow >= 0 ? (unsigned)s_breakRow : 0;
        if (order != XM_CurrentOrder) s_loopRow = 0;
        s_jumpOrder = s_breakRow = -1;
        setPosition(order, row);
    } else if (++XM_CurrentRow >= s_rows) {
        s_loopRow = 0;
        setPosition(XM_CurrentOrder + 1, 0);
    }
}

void XM_SetMusicVolume(uint32_t volume) { s_masterVolume = volume; }

void XM_PlaySoundEffect(unsigned voice, unsigned instrument, unsigned note, unsigned volume) {
    if (!s_header || voice >= 24 || !instrument || instrument > s_header->numInstruments) return;
    if (note < 1 || note > 96) return;
    uint8_t si = s_instruments[instrument - 1].keymap[note - 1];
    if (si >= s_header->numSamples) return;
    const struct XMSample* s = &s_samples[si];
    int realNote = (int)note - 1 + s->relnote;
    if (realNote < 0 || realNote >= 119 || !s->spuLength) return;
    if (volume > 64) volume = 64;
    // The song may have just keyed voices on, let the SPU see that first.
    spuWaitKeys();
    SPU_VOICES[voice].sampleRate = periodToPitch(notePeriod(realNote, s->finetune), s->rateShift);
    SPU_VOICES[voice].sampleStartAddr = (s_spuBase + s->spuOffset + (s->pad / 28) * 16) >> 3;
    voiceSetup(s, voice);
    writeMasks();
    if (voice < 16) {
        SPU_KEY_ON_LOW = 1u << voice;
    } else {
        SPU_KEY_ON_HIGH = 1u << (voice - 16);
    }
    // after the key-on, so whatever was playing on this voice does not sound at the new volume
    // 0x4000 would be full volume with the phase inverted
    SPU_VOICES[voice].volumeLeft = SPU_VOICES[voice].volumeRight = volume < 64 ? volume << 8 : 0x3fff;
    // And the next XM_Poll or sound effect must not replace this key-on.
    spuWaitKeys();
}

void XM_Silence(void) {
    if (!s_shared) spuInit(0x3800);
    for (unsigned i = 0; i < (s_shared ? XM_Channels : 24); i++) spuResetVoice(i);
}
