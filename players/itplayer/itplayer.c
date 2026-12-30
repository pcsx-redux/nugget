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

#include "players/itplayer/itplayer.h"

#include <stddef.h>
#include <stdint.h>

#include "common/hardware/hwregs.h"
#include "common/hardware/spu.h"
#include "common/hardware/spuinit.h"
#include "common/hardware/spuupload.h"

// Written from the format's documentation and checked against reference renders of the same songs.

_Static_assert(sizeof(struct ITSongHeader) == 216, "song header");
_Static_assert(sizeof(struct ITEnvelope) == 82, "envelope record");
_Static_assert(sizeof(struct ITInstrument) == 500, "instrument record");
_Static_assert(sizeof(struct ITSample) == 48, "sample record");
_Static_assert(sizeof(struct ITMacros) == 288, "macro table");
_Static_assert(sizeof(struct ITReverb) == 72, "reverb record");

#define SPU_BASE 0x1010
#define SPU_ENDX_LOW HW_U16(0x1f801d9c)
#define SPU_ENDX_HIGH HW_U16(0x1f801d9e)

// A note played without tone portamento leaves no target, so a later G without a note does nothing;
// reaching the target clears it too.
#define NO_TARGET INT32_MIN
#define NO_VOICE 0xff
#define NO_TICK 0xffffffff

// How the last note of a channel ended, once it has no voice.
enum { ENDED_FOR_GOOD, ENDED_BY_CUT_EFFECT, ENDED_BY_ENVELOPE };
#define SURROUND 100

// With linear slides, pitches are in 1/256 semitone units, 0 for C-5. With Amiga slides they are
// periods, 1712 for 8363 Hz, in 1/256 units; the sample's own rate is part of the period then, and not
// of the linear pitch. Either way slides are counted in units of which a coarse slide step (E01) is 4
// and an extra fine one (EE1) is 1: 1/64 semitone, or one period unit.

enum { CMD_NOISE = 1, CMD_PMOD = 2, CMD_REVERB = 4, CMD_ADSR = 8 };

// A note that has an SPU voice. The one a channel plays is its foreground note; New Note Actions leave
// others behind it in the background.
struct ITVoice {
    const struct ITInstrument* instrument;
    const struct ITSample* sample;
    int32_t pitch;        // base pitch or period, with slides
    int32_t outVibrato;   // for this tick
    int32_t outSemitone;  // arpeggio, 1/256 semitones, for this tick
    uint8_t active, background, fresh;
    uint8_t channel, note, volume, channelVolume, pan;
    int8_t panSwing;
    int8_t volumeSwing;
    int16_t panDelta;       // panbrello, 1/256ths
    int8_t outVolumeDelta;  // tremolo, for this tick
    uint8_t muted;          // tremor, for this tick
    uint8_t keyOn, fading, nna;
    uint8_t released;     // by a key off or a note fade in the pattern
    uint8_t envUsed;      // bit 0 volume, 1 pan, 2 pitch
    uint8_t envOn;        // the ones that move: an envelope turned off stays where it is
    uint32_t envTick[3];  // vol, pan, pitch: the next tick to play
    uint32_t envHeld[3];  // the last one played, or NO_TICK
    int16_t fade;         // 1024 down to 0
    uint8_t vibPos;
    uint16_t vibDepth;  // sample vibrato, 1/256ths
    uint8_t spu;        // CMD_ bits
    uint16_t adsrLo, adsrHi;
    uint32_t level;  // last volume, to find the quietest voice
    // sustain loop exit: 0 not started, 1 the voice is on its way to the tail, 3 it gets there during this
    // tick, and its loop is to be written on the next, 2 nothing left to do
    uint8_t tail;
    uint32_t position;  // samples since the start of the stored sample, or left before the loop write
    uint32_t left;
};

struct ITChannel {
    uint8_t voice;       // the foreground note's, or NO_VOICE
    uint8_t fixedVoice;  // for pitch modulation, or NO_VOICE
    const struct ITInstrument* instrument;
    const struct ITSample* sample;
    int32_t target;  // tone portamento target, NO_TARGET for none
    uint8_t note;    // last note played, 0..119
    uint8_t volume;  // note volume, 0..64
    uint8_t channelVolume;
    uint8_t pan;       // the channel's, 0..64 or SURROUND
    uint8_t notePan;   // the note's, which its instrument or sample can set
    int16_t panDelta;  // panbrello, 1/256ths; stays until the next note or panning
    uint8_t muted;
    // effect memories
    uint8_t volSlide, pitchSlide, portaSpeed, volColSlide, chanVolSlide, panSlide, globalSlide, tempoSlide;
    uint8_t vibSpeed, vibDepth, vibPos, tremSpeed, tremDepth, tremPos, panbSpeed, panbDepth, panbPos;
    uint8_t ended;
    uint8_t envUsed, envOn;  // the voice's
    uint8_t vibWave, vibFine, tremWave, panbWave;
    uint8_t offset, highOffset, arpeggio, retrig, retrigCount, tremor, tremorCount, tremorOff, special, macro;
    uint8_t loopRow, loopCount;
    uint8_t spu;
    uint16_t adsrLo, adsrHi;
    // this row's cell
    uint8_t mask;  // bit 0 note, 1 instrument, 2 volume column, 3 effect
    uint8_t cellNote, cellInstrument, cellVolume, cellEffect, cellParam;
    uint8_t delay;
};

static struct ITChannel s_channels[64];
static struct ITVoice s_voices[24];
static const uint8_t* s_song;
static const struct ITSongHeader* s_header;
static const uint8_t* s_orders;
static const struct ITPatternEntry* s_patterns;
static const struct ITInstrument* s_instruments;
static const struct ITSample* s_samples;
static const struct ITMacros* s_macros;
static const uint8_t* s_rowPointer;
static unsigned s_rows;
static unsigned s_patternDelay, s_inDelay, s_tickDelay, s_delaySeen;
static int s_jumpOrder, s_breakRow;
static int s_loopTo;
static uint32_t s_keyOn, s_keyOff;
static uint32_t s_noiseMask, s_pmodMask, s_reverbMask, s_writtenMasks[3];
static uint16_t s_spuCtrl, s_writtenCtrl;
static uint32_t s_reserved;  // voices owned by a channel, for pitch modulation
static uint16_t s_pendingVol[24][2];
static uint32_t s_masterVolume = 16384;
static uint32_t s_mixScale;
static uint16_t s_exp2[769];  // 2^(i/768) in Q15
static uint32_t s_hblankStep, s_hblankFraction;
static uint32_t s_tickSamples, s_tickRemainder;
static uint32_t s_random;

unsigned IT_Voices;
unsigned IT_Channels;
unsigned IT_SongLength;
unsigned IT_CurrentOrder;
unsigned IT_CurrentPattern;
unsigned IT_CurrentRow;
unsigned IT_Speed;
unsigned IT_Tick;
unsigned IT_Tempo;
unsigned IT_GlobalVolume;
uint32_t IT_hblanks;

// The first quarter of a 256-step sine.
static const uint8_t c_sine[65] = {
    0,  2,  3,  5,  6,  8,  9,  11, 12, 14, 16, 17, 19, 20, 22, 23, 24, 26, 27, 29, 30, 32,
    33, 34, 36, 37, 38, 39, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56,
    56, 57, 58, 59, 59, 60, 60, 61, 61, 62, 62, 62, 63, 63, 63, 64, 64, 64, 64, 64, 64,
};

static void initTables(void) {
    if (s_exp2[0]) return;
    // 2^(1/768) in Q30, iterated in Q30 so the rounding error stays far below a Q15 step.
    uint32_t v = 1u << 30;
    for (unsigned i = 0; i < 769; i++) {
        s_exp2[i] = i == 768 ? 65535 : v >> 15;
        v = ((uint64_t)v * 1074711351u) >> 30;
    }
}

static unsigned randomByte(void) {
    s_random = s_random * 1103515245u + 12345u;
    return (s_random >> 16) & 0xff;
}

static int clamp(int v, int low, int high) { return v < low ? low : v > high ? high : v; }

static void advanceHblanks(void) {
    s_hblankFraction += s_hblankStep;
    IT_hblanks = s_hblankFraction >> 16;
    s_hblankFraction &= 0xffff;
}

// A tick lasts 2.5 / tempo seconds.
static void setTempo(int tempo) {
    tempo = clamp(tempo, 32, 255);
    IT_Tempo = tempo;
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
    s_hblankStep = (base << 16) / (uint32_t)tempo;
}

// Pitch math.

static int linear(void) { return s_header->flags & 1; }
static int oldEffects(void) { return s_header->flags & 2; }

// 2^(units / 3072) as a Q15 mantissa and an octave.
static uint32_t exponential(int32_t units, int32_t* octave) {
    int32_t o = units >= 0 ? units / 3072 : -((-units + 3071) / 3072);
    *octave = o;
    uint32_t u = units - o * 3072;
    uint32_t a = s_exp2[u >> 2], b = s_exp2[(u >> 2) + 1];
    return a + (((b - a) * (u & 3)) >> 2);
}

// Shifts a 64 bit value right, with a plain variable shift this would need libgcc's __lshrdi3. Saturates
// to 32 bits.
static uint32_t shiftRight(uint64_t v, int shift) {
    uint32_t hi = v >> 32, lo = (uint32_t)v;
    if (shift < 0) return v ? 0xffffffff : 0;
    if (shift > 63) return 0;
    if (shift >= 32) return hi >> (shift - 32);
    if (shift == 0) return hi ? 0xffffffff : lo;
    if (hi >> shift) return 0xffffffff;
    return (lo >> shift) | (hi << (32 - shift));
}

// The pitch of a note, 0 for C-5, on a sample.
static int32_t notePitch(const struct ITSample* s, int note) {
    int32_t units = (note - 60) * 256;
    if (linear()) return units;
    // the period is 14317056 / Hz
    int32_t octave;
    uint32_t e = exponential(-units, &octave);
    uint32_t c5 = s->c5speed ? s->c5speed : 1;
    uint32_t period = shiftRight((uint64_t)(3665166336u / c5) * e, 15 - octave);
    return period > 0x0fffffff ? 0x0fffffff : period;
}

// Slides a pitch by a number of slide units, positive is up.
static int32_t slidePitch(int32_t pitch, int32_t units) {
    if (linear()) return clamp(pitch + units * 4, -60 * 256, 70 * 256);
    return clamp(pitch - units * 256, 1, 0x0fffffff);
}

// The pitch that plays another sample at the rate this pitch plays the first one.
static int32_t movePitch(const struct ITSample* from, const struct ITSample* to, int32_t pitch) {
    if (!linear() || from->c5speed == to->c5speed) return pitch;
    // the largest number of units, 1/3072 octave, that doesn't take the new sample over the rate
    int32_t units = -32768;
    for (int32_t step = 32768; step; step >>= 1) {
        int32_t octave;
        uint32_t e = exponential(units + step, &octave);
        if (shiftRight((uint64_t)to->c5speed * e, 7 - octave) <= from->c5speed << 8) units += step;
    }
    return clamp(pitch + units, -60 * 256, 70 * 256);
}

// The SPU pitch register for a voice's pitch, raised by a number of 1/256 semitones.
static uint16_t samplePitch(const struct ITSample* s, int32_t pitch, int32_t raise) {
    int32_t octave;
    uint32_t p;
    if (linear()) {
        // c5speed * 2^(pitch / 3072) * 4096 / 44100, and 4096 / 44100 in Q24 is 1558261
        uint32_t e = exponential(pitch + raise, &octave);
        uint32_t rate = ((uint64_t)s->c5speed * s->scale) >> 8;  // Q8
        p = shiftRight((((uint64_t)rate * 1558261u) >> 16) * e, 15 + 24 + 8 - 16 - 1 - octave);
    } else {
        // 14317056 * 256 * 4096 / 44100 in Q3, over the period
        uint32_t e = exponential(raise, &octave);
        p = shiftRight((uint64_t)(2723353330u / (uint32_t)(pitch < 1 ? 1 : pitch)) * e, 15 + 3 - 1 - octave);
        p = ((uint64_t)p * s->scale) >> 16;
    }
    p = (p >> 1) + (p & 1);
    return p > 0x3fff ? 0x3fff : p;
}

// -64 to 64, for a position in 1/256ths of a cycle.
static int waveform(unsigned wave, unsigned pos) {
    pos &= 255;
    switch (wave) {
        case 1:  // ramp down
            return 64 - (int)(pos >> 1);
        case 2:  // square
            return pos < 128 ? 64 : 0;
        case 3:
            return (int)(randomByte() >> 1) - 64;
        default: {
            unsigned q = pos & 127;
            int v = c_sine[q > 64 ? 128 - q : q];
            return pos & 128 ? -v : v;
        }
    }
}

// Envelopes.

// The value at a tick, in 1/256ths. *ended is set from the last node on.
static int envelopeValue(const struct ITEnvelope* env, unsigned tick, int* ended) {
    unsigned i = 0;
    unsigned count = env->count;
    *ended = 0;
    if (count == 0) return 0;
    while ((i + 1) < count && env->ticks[i + 1] <= tick) i++;
    int32_t v0 = env->values[i] * 256;
    if ((i + 1) >= count) {
        *ended = 1;
        return v0;
    }
    int32_t t0 = env->ticks[i], t1 = env->ticks[i + 1];
    if (t1 <= t0 || (int32_t)tick < t0) return v0;
    return v0 + (env->values[i + 1] * 256 - v0) * ((int32_t)tick - t0) / (t1 - t0);
}

static uint32_t envelopeAdvance(const struct ITEnvelope* env, uint32_t tick, int keyOn) {
    // at the end, it stays right behind the last node
    if (env->count && tick <= env->ticks[env->count - 1]) tick++;
    if ((env->flags & 4) && keyOn) {
        if (tick > env->ticks[env->sustainEnd]) tick = env->ticks[env->sustainStart];
    } else if (env->flags & 2) {
        if (tick > env->ticks[env->loopEnd]) tick = env->ticks[env->loopStart];
    }
    return tick;
}

// Patterns.

static const uint8_t* rowAt(unsigned pattern, unsigned row) {
    const uint8_t* p = s_song + s_patterns[pattern].offset;
    while (row--) {
        while (*p) {
            uint8_t mask = p[1];
            p += 2 + !!(mask & 1) + !!(mask & 2) + !!(mask & 4) + 2 * !!(mask & 8);
        }
        p++;
    }
    return p;
}

static void setPosition(unsigned order, unsigned row) {
    for (unsigned guard = 0; guard <= IT_SongLength; guard++) {
        if (order >= IT_SongLength || s_orders[order] == 255) order = 0;
        if (s_orders[order] < 254) break;
        order++;
    }
    if (s_orders[order] >= 254) {
        // everything before the first end marker is skipped: start past it
        for (order = 0; s_orders[order] >= 254; order++);
    }
    IT_CurrentOrder = order;
    IT_CurrentPattern = s_orders[order];
    s_rows = s_patterns[IT_CurrentPattern].rows;
    if (row >= s_rows) row = 0;
    IT_CurrentRow = row;
    s_rowPointer = rowAt(IT_CurrentPattern, row);
}

static void readRow(void) {
    for (unsigned c = 0; c < IT_Channels; c++) s_channels[c].mask = 0;
    const uint8_t* p = s_rowPointer;
    while (*p) {
        unsigned c = (p[0] - 1) & 63;
        uint8_t mask = p[1];
        p += 2;
        if (c >= IT_Channels) {
            p += !!(mask & 1) + !!(mask & 2) + !!(mask & 4) + 2 * !!(mask & 8);
            continue;
        }
        struct ITChannel* ch = &s_channels[c];
        ch->mask = mask;
        if (mask & 1) ch->cellNote = *p++;
        if (mask & 2) ch->cellInstrument = *p++;
        if (mask & 4) ch->cellVolume = *p++;
        if (mask & 8) {
            ch->cellEffect = *p++;
            ch->cellParam = *p++;
        }
        // a note its instrument has no sample for: it isn't played, and if the instrument is in the cell,
        // nothing in the cell is
        if ((mask & 1) && ch->cellNote < 120) {
            const struct ITInstrument* ins = ch->instrument;
            if ((mask & 2) && ch->cellInstrument && ch->cellInstrument <= s_header->numInstruments) {
                ins = &s_instruments[ch->cellInstrument - 1];
            }
            if (ins && !ins->keymap[ch->cellNote][1]) ch->mask &= mask & 2 ? 0 : ~1;
        }
    }
    s_rowPointer = p + 1;
}

// Voices.

static unsigned voiceIndex(const struct ITVoice* v) { return v - s_voices; }

static struct ITVoice* foreground(struct ITChannel* ch) { return ch->voice == NO_VOICE ? NULL : &s_voices[ch->voice]; }

// Silences a voice and gives it back.
static void freeVoice(struct ITVoice* v) {
    unsigned voice = voiceIndex(v);
    if (!v->background && s_channels[v->channel].voice == voice) s_channels[v->channel].voice = NO_VOICE;
    v->active = 0;
    s_keyOn &= ~(1u << voice);
    // off for good, and not only silent: the voice above may be modulated by this one
    SPU_VOICES[voice].adsrHi = 0;
    s_keyOff |= 1u << voice;
    SPU_VOICES[voice].volumeLeft = 0;
    SPU_VOICES[voice].volumeRight = 0;
}

static void keyOff(struct ITVoice* v) {
    if (!v->keyOn) return;
    v->keyOn = 0;
    v->released = 1;
    const struct ITEnvelope* env = &v->instrument->vol;
    if (v->spu & CMD_ADSR) {
        s_keyOff |= 1u << voiceIndex(v);
    } else if (!(v->envUsed & 1) || (env->flags & 2)) {
        v->fading = 1;
    }
    if ((v->sample->flags & 4) && v->tail == 0) {
        // The write holds against the loop start flags the voice still goes through, until the next key
        // on, so the voice finishes its pass and then goes on in the tail.
        SPU_VOICES[voiceIndex(v)].sampleRepeatAddr = (SPU_BASE + v->sample->tailOffset) >> 3;
        v->tail = 2;
        if (v->sample->tailLoopOffset && v->sample->tailLoopOffset != v->sample->tailOffset) {
            // The tail's loop starts further in: that address can only be written once the voice is in
            // the tail, so work out how much is left before that.
            const struct ITSample* s = v->sample;
            uint32_t pos = v->position >> 12, start = s->headSamples - s->loopLength;
            if (pos >= s->headSamples) pos = start + (pos - start) % s->loopLength;
            v->left = ((s->headSamples - pos) << 12) + (128 << 12);
            v->tail = 1;
        }
    }
}

// A voice for a new note: a free one, else the quietest background note's, else the quietest one's.
static unsigned allocateVoice(void) {
    unsigned best = NO_VOICE;
    uint32_t bestLevel = 0xffffffff;
    for (unsigned i = 0; i < IT_Voices; i++) {
        if (s_reserved & (1u << i)) continue;
        struct ITVoice* v = &s_voices[i];
        if (!v->active) return i;
        if (v->fresh) continue;  // started on this tick
        uint32_t level = v->level | (v->background ? 0 : 0x80000000);
        if (level < bestLevel) best = i, bestLevel = level;
    }
    if (best != NO_VOICE) freeVoice(&s_voices[best]);
    return best;
}

static void noteAction(struct ITVoice* v, unsigned action) {
    switch (action) {
        case 0:
            freeVoice(v);
            break;
        case 2:
            keyOff(v);
            break;
        case 3:
            v->fading = 1;
            break;
    }
}

// Makes room for a new note on a channel, following the New Note Action and duplicate check of the notes
// already there, and returns the new note's voice.
static unsigned newNoteVoice(struct ITChannel* ch, const struct ITInstrument* ins, const struct ITSample* s,
                             unsigned note) {
    unsigned channel = ch - s_channels;
    if (ch->fixedVoice != NO_VOICE) return ch->fixedVoice;
    for (unsigned i = 0; i < IT_Voices; i++) {
        struct ITVoice* v = &s_voices[i];
        if (!v->active || v->channel != channel || v->instrument != ins || (s_reserved & (1u << i))) continue;
        unsigned dct = ins->dct;
        if (dct == 0 || (dct == 1 && v->note != note) || (dct == 2 && v->sample != s)) continue;
        noteAction(v, ins->dca == 0 ? 0 : ins->dca + 1);
    }
    struct ITVoice* old = foreground(ch);
    if (old) {
        if (old->nna == 0 || old->level == 0) return ch->voice;
        noteAction(old, old->nna);
        old->background = 1;
        ch->voice = NO_VOICE;
    }
    return allocateVoice();
}

static uint32_t sampleAddress(const struct ITSample* s, uint32_t offset, struct ITVoice* v) {
    uint32_t pos = ((uint64_t)offset * s->scale) >> 16;
    // an offset at or past the end of the sample, or of its loop, plays it from the start
    if (pos >= s->length) pos = 0;
    if (v) v->position = (pos / 28 * 28) << 12;
    return (SPU_BASE + s->spuOffset + (pos / 28) * 16) >> 3;
}

static void keyVoice(struct ITVoice* v, uint32_t offset) {
    unsigned voice = voiceIndex(v);
    v->tail = 0;
    SPU_VOICES[voice].sampleStartAddr = sampleAddress(v->sample, offset, v);
    // A note that starts inside its loop doesn't go through the block that sets the repeat address, and a
    // key on leaves the last note's there.
    const struct ITSample* s = v->sample;
    uint32_t loop = s->spuOffset + s->loopStart / 28 * 16;
    SPU_VOICES[voice].sampleRepeatAddr = (SPU_BASE + loop) >> 3;
    SPU_VOICES[voice].adsrLo = (v->spu & CMD_ADSR) ? v->adsrLo : 0x000f;
    SPU_VOICES[voice].adsrHi = (v->spu & CMD_ADSR) ? v->adsrHi : 0x0000;
    s_keyOff &= ~(1u << voice);
    s_keyOn |= 1u << voice;
    v->fresh = 1;
}

static uint32_t cellOffset(struct ITChannel* ch) {
    if (!(ch->mask & 8) || ch->cellEffect != 15) return 0;
    if (ch->cellParam) ch->offset = ch->cellParam;
    return ((uint32_t)ch->highOffset << 16) | ((uint32_t)ch->offset << 8);
}

static unsigned envelopeSwitches(const struct ITInstrument* ins) {
    return (ins->vol.flags & 1) | (ins->pan.flags & 1) << 1 | (ins->pitch.flags & 1) << 2;
}

static void resetEnvelopes(struct ITVoice* v, const struct ITVoice* carry) {
    const struct ITEnvelope* env[3] = {&v->instrument->vol, &v->instrument->pan, &v->instrument->pitch};
    for (unsigned i = 0; i < 3; i++) {
        const int carried = carry && (env[i]->flags & 8) && carry->instrument == v->instrument && carry->keyOn;
        v->envTick[i] = carried ? carry->envTick[i] : 0;
        v->envHeld[i] = carried ? carry->envHeld[i] : NO_TICK;
    }
    v->envUsed = v->envOn = envelopeSwitches(v->instrument);
}

// Starts the envelopes of a note that goes on again: all of them, or only those the instrument, which may be a
// new one, has none for. Which of them are switched on doesn't change.
static void changeEnvelopes(struct ITVoice* v, int all) {
    const struct ITEnvelope* env[3] = {&v->instrument->vol, &v->instrument->pan, &v->instrument->pitch};
    for (unsigned i = 0; i < 3; i++) {
        if (all || !(env[i]->flags & 1)) v->envTick[i] = 0, v->envHeld[i] = NO_TICK;
    }
}

static void setPan(struct ITChannel* ch, unsigned pan) {
    ch->pan = ch->notePan = pan;
    ch->panDelta = 0;
    struct ITVoice* v = foreground(ch);
    if (v) v->panSwing = 0;
}

// The sample of an instrument for a note, or NULL.
static const struct ITSample* noteSample(const struct ITInstrument* ins, unsigned note) {
    unsigned i = ins->keymap[note][1];
    return i && i <= s_header->numSamples ? &s_samples[i - 1] : NULL;
}

// The note and instrument of a cell.
static void startNote(struct ITChannel* ch) {
    struct ITVoice* v = foreground(ch);
    int porta = (ch->mask & 8) && (ch->cellEffect == 7 || ch->cellEffect == 12);
    if ((ch->mask & 4) && ch->cellVolume >= 193 && ch->cellVolume <= 202) porta = 1;
    unsigned note = (ch->mask & 1) ? ch->cellNote : 0x100;
    int restart = 0, fade = 0;
    // the sample that plays stays with compatible Gxx, or without another instrument
    const int keepSample =
        porta && v && ((s_header->flags & 4) || (!(ch->mask & 2) && ch->instrument == v->instrument));

    if (ch->mask & 2) {
        unsigned i = ch->cellInstrument;
        if (i && i <= s_header->numInstruments) {
            const struct ITInstrument* ins = &s_instruments[i - 1];
            const struct ITSample* s =
                keepSample && note < 120 ? v->sample : noteSample(ins, note < 120 ? note : ch->note);
            int changed = v && v->instrument != ins, change = 0;
            if (note == 0x100 && !v) {
                // an instrument alone starts a note again that ended by itself
                restart = s && ch->ended != ENDED_FOR_GOOD;
                if (!restart) s = ch->sample;
            } else if (note == 0x100 && changed && s && !v->released) {
                // so does another instrument while the note plays, but tone portamento only takes that over
                change = porta && (s == v->sample || (s_header->flags & 4));
                restart = !change;
                if (change) s = v->sample;
            } else if (note == 0x100) {
                // The same one, or any once the note is released, sets the volume back to the sample's. With old
                // effects, or in a compatible Gxx, it also starts the envelopes and the fadeout again.
                s = ch->sample;
                if (porta ? s_header->flags & 4 : oldEffects()) {
                    changeEnvelopes(v, 1);
                    v->fade = 1024;
                }
            } else if (note >= 120 && note != 254 && oldEffects() && !porta) {
                // With old effects, a key off or a fade with an instrument starts all of that again, or the note
                // if it had ended by itself, and that is all a key off does.
                if (v) {
                    if (!v->released) v->instrument = ins;
                    changeEnvelopes(v, 1);
                    v->fade = 1024;
                    if (note == 255) v->fading = 0;
                } else if (s && ch->ended == ENDED_BY_ENVELOPE) {
                    restart = 1;
                    fade = note != 255;
                }
                if (note == 255) note = 0x100;
            } else if (note < 120 && porta && v && (changed || (s_header->flags & 4))) {
                // Tone portamento takes over another instrument, and with compatible Gxx also starts the same
                // one again.
                change = 1;
            }
            ch->instrument = ins;
            if (!porta) ch->envUsed = ch->envOn = envelopeSwitches(ins);
            if (s) ch->volume = s->volume;
            if (change) {
                v->instrument = ins;
                v->nna = ins->nna;
                changeEnvelopes(v, s_header->flags & 4);
                v->fade = 1024;
                v->fading = v->released = 0;
                v->keyOn = 1;
            }
        }
    }
    if (restart) note = ch->note;
    if (note == 0x100) return;
    if (note == 255) {
        if (v) keyOff(v);
        return;
    }
    if (note == 254) {
        ch->ended = ENDED_FOR_GOOD;
        if (v) freeVoice(v);
        return;
    }
    if (note >= 120) {
        if (v) v->fading = v->released = 1;
        return;
    }
    if (!ch->instrument) return;
    const struct ITInstrument* ins = ch->instrument;
    const struct ITSample* s = keepSample ? v->sample : noteSample(ins, note);
    ch->note = note;
    ch->ended = ENDED_FOR_GOOD;
    if (!s || !s->spuLength) {
        if (v) freeVoice(v);
        return;
    }
    ch->notePan = ch->pan;
    if (!(ins->defaultPan & 128)) ch->notePan = ins->defaultPan;
    if (s->defaultPan & 128) ch->notePan = s->defaultPan & 127;
    int32_t pitch = notePitch(s, ins->keymap[note][0]);
    if (porta && v) {
        ch->target = pitch;
        if (v->sample == s && !restart) return;
        // a new sample takes over at the rate the old one had
        pitch = movePitch(v->sample, s, v->pitch);
    } else {
        ch->target = NO_TARGET;
    }
    struct ITVoice before;
    int hadVoice = v != NULL;
    if (v) before = *v;
    unsigned voice = newNoteVoice(ch, ins, s, note);
    if (voice == NO_VOICE) return;
    ch->sample = s;
    ch->voice = voice;
    v = &s_voices[voice];
    v->instrument = ins;
    v->sample = s;
    v->active = 1;
    v->background = 0;
    v->channel = ch - s_channels;
    v->note = note;
    v->pitch = pitch;
    // another channel may already have set these for the note that was on this voice
    v->outVibrato = 0;
    v->outSemitone = 0;
    v->outVolumeDelta = 0;
    v->muted = 0;
    v->keyOn = 1;
    v->fading = 0;
    v->fade = 1024;
    v->nna = ins->nna;
    v->vibPos = 0;
    v->vibDepth = 0;
    v->level = 0xffff;
    v->spu = ch->spu;
    v->adsrLo = ch->adsrLo;
    v->adsrHi = ch->adsrHi;
    v->volumeSwing = ins->randomVolume ? ((int)randomByte() - 128) * ins->randomVolume / 128 : 0;
    v->panSwing = ins->randomPan ? ((int)randomByte() - 128) * ins->randomPan / 128 : 0;
    if (ins->pitchPanSeparation && ch->notePan != SURROUND) {
        ch->notePan = clamp(ch->notePan + ((int)note - ins->pitchPanCenter) * ins->pitchPanSeparation / 8, 0, 64);
    }
    resetEnvelopes(v, hadVoice ? &before : NULL);
    if (porta && hadVoice && (restart || !(ch->mask & 2))) {
        // tone portamento to another sample, by an instrument alone or an earlier one: the envelopes go on
        for (unsigned i = 0; i < 3; i++) v->envTick[i] = before.envTick[i], v->envHeld[i] = before.envHeld[i];
        changeEnvelopes(v, 0);
        v->envUsed = before.envUsed;
        v->envOn = before.envOn;
    } else if (!(ch->mask & 2)) {
        // without an instrument in the cell, what S77 to S7C switched stays
        v->envUsed = ch->envUsed;
        v->envOn = ch->envOn;
    }
    ch->envUsed = v->envUsed;
    ch->envOn = v->envOn;
    ch->vibPos = 0;
    ch->panDelta = 0;
    keyVoice(v, cellOffset(ch));
    v->released = v->fading = fade;
}

// Effects.

static void slideValue(uint8_t* v, int delta, int max) { *v = clamp(*v + delta, 0, max); }

// Dxy and the like: fine slides on the first tick, normal ones on the others.
static void slide(uint8_t* v, uint8_t param, int max, int first) {
    unsigned x = param >> 4, y = param & 15;
    if (y == 15 && x) {
        if (first) slideValue(v, x, max);
    } else if (x == 15 && y) {
        if (first) slideValue(v, -(int)y, max);
    } else if (!first) {
        if (y == 0) {
            slideValue(v, x, max);
        } else if (x == 0) {
            slideValue(v, -(int)y, max);
        }
    }
}

// Dxy proper also slides on the first tick at the highest speed.
static void volumeSlide(struct ITChannel* ch, int first) {
    slide(&ch->volume, ch->volSlide, 64, first && ch->volSlide != 0x0f && ch->volSlide != 0xf0);
}

static void pitchSlide(struct ITVoice* v, uint8_t param, int up, int first) {
    int32_t d;
    if (param >= 0xf0) {
        if (!first) return;
        d = (param & 15) * 4;
    } else if (param >= 0xe0) {
        if (!first) return;
        d = param & 15;
    } else {
        if (first) return;
        d = param * 4;
    }
    v->pitch = slidePitch(v->pitch, up ? d : -d);
}

static uint8_t* portaMemory(struct ITChannel* ch) { return s_header->flags & 4 ? &ch->portaSpeed : &ch->pitchSlide; }

static void tonePortamento(struct ITChannel* ch, struct ITVoice* v, unsigned speed, int first) {
    if (first || !v || ch->target == NO_TARGET) return;
    int32_t units = speed * 4;
    int up = linear() ? v->pitch < ch->target : v->pitch > ch->target;
    int32_t p = slidePitch(v->pitch, up ? units : -units);
    if (linear() == up ? p >= ch->target : p <= ch->target) {
        p = ch->target;
        ch->target = NO_TARGET;
    }
    v->pitch = p;
}

static void vibrato(struct ITChannel* ch, struct ITVoice* v, int fine, int first) {
    if (!v) return;
    // with old effects, vibrato is upside down, twice as deep, and doesn't move on the first tick
    if (!oldEffects() || !first) ch->vibPos += ch->vibSpeed * 4;
    int d = waveform(ch->vibWave, ch->vibPos) * ch->vibDepth * (fine ? 1 : 4);
    if (oldEffects()) d *= -2;
    v->outVibrato = d;
}

static void tremolo(struct ITChannel* ch, struct ITVoice* v, int first) {
    if (!v) return;
    v->outVolumeDelta = clamp((waveform(ch->tremWave, ch->tremPos) * ch->tremDepth) >> 5, -64, 64);
    // with old effects, it doesn't move on the first tick either
    if (!oldEffects() || !first) ch->tremPos += ch->tremSpeed * 4;
}

static void panbrello(struct ITChannel* ch) {
    ch->panDelta = waveform(ch->panbWave, ch->panbPos) * ch->panbDepth * 8;
    ch->panbPos += ch->panbSpeed;
}

static const uint8_t c_volColPorta[10] = {0, 1, 4, 8, 16, 32, 64, 96, 128, 255};

static void volumeColumn(struct ITChannel* ch, int first) {
    if (!(ch->mask & 4)) return;
    unsigned c = ch->cellVolume;
    if (c <= 64) {
        if (first) ch->volume = c;
    } else if (c <= 104) {
        // a, b: fine slides, c, d: slides, sharing one memory
        unsigned kind = (c - 65) / 10, x = (c - 65) % 10;
        if (first && x) ch->volColSlide = x;
        if (kind < 2 ? first && !s_inDelay : !first)
            slideValue(&ch->volume, kind & 1 ? -(int)ch->volColSlide : ch->volColSlide, 64);
    } else if (c <= 124) {
        if (first && (c - 105) % 10) ch->pitchSlide = (c - 105) % 10 * 4;
    } else if (c >= 128 && c <= 192) {
        if (first) setPan(ch, c - 128);
    } else if (c > 193 && c <= 202) {
        if (first) *portaMemory(ch) = c_volColPorta[c - 193];
    } else if (c > 203 && c <= 212) {
        if (first) ch->vibDepth = c - 203;
    }
}

// What the volume column does to the pitch, which comes after the effect.
static void volumeColumnPitch(struct ITChannel* ch, int first) {
    struct ITVoice* v = foreground(ch);
    if (!(ch->mask & 4) || !v) return;
    unsigned c = ch->cellVolume;
    if (c >= 105 && c <= 124) {
        if (!first) v->pitch = slidePitch(v->pitch, (c >= 115 ? 4 : -4) * ch->pitchSlide);
    } else if (c >= 193 && c <= 202) {
        tonePortamento(ch, v, *portaMemory(ch), first);
    } else if (c >= 203 && c <= 212) {
        vibrato(ch, v, 0, first);
    }
}

// The voices a channel left in the background.
static void pastNoteAction(struct ITChannel* ch, unsigned action) {
    for (unsigned i = 0; i < IT_Voices; i++) {
        struct ITVoice* v = &s_voices[i];
        if (v->active && v->background && v->channel == ch - s_channels) noteAction(v, action);
    }
}

static void runMacro(struct ITChannel* ch, unsigned param) {
    if (!s_macros) return;
    unsigned offset = s_macros->offsets[param < 128 ? ch->macro : param - 128 + 16];
    if (!offset) return;
    const uint8_t* p = (const uint8_t*)s_macros + offset;
    while (*p) {
        unsigned command = *p++;
        unsigned value = command & 0x80 ? param & 127 : *p++;
        unsigned bit = 0, on = value != 0;
        switch (command & 0x7f) {
            case IT_MACRO_NOISE:
                bit = CMD_NOISE;
                on = value < 64;
                if (on) s_spuCtrl = (s_spuCtrl & ~0x3f00) | (value << 8);
                break;
            case IT_MACRO_PMOD:
                bit = CMD_PMOD;
                break;
            case IT_MACRO_REVERB:
                bit = CMD_REVERB;
                break;
            case IT_MACRO_REVERB_DEPTH:
                SPU_REVERB_LEFT = value << 8;
                SPU_REVERB_RIGHT = value << 8;
                break;
            case IT_MACRO_ADSR:
                bit = CMD_ADSR;
                break;
            case IT_MACRO_ATTACK:
                ch->adsrLo = (ch->adsrLo & ~0x7f00) | (value << 8);
                break;
            case IT_MACRO_DECAY:
                ch->adsrLo = (ch->adsrLo & ~0x00f0) | ((value & 15) << 4);
                break;
            case IT_MACRO_SUSTAIN_LEVEL:
                ch->adsrLo = (ch->adsrLo & ~0x000f) | (value & 15);
                break;
            case IT_MACRO_SUSTAIN_RATE:
                ch->adsrHi = (ch->adsrHi & ~0x1fc0) | (value << 6);
                break;
            case IT_MACRO_RELEASE:
                ch->adsrHi = (ch->adsrHi & ~0x001f) | (value & 31);
                break;
            case IT_MACRO_ADSR_MODES:
                ch->adsrLo = (ch->adsrLo & 0x7fff) | ((value & 1) << 15);
                ch->adsrHi =
                    (ch->adsrHi & 0x1fdf) | (value & 2 ? 0 : 0x4000) | ((value & 4) << 13) | ((value & 8) << 2);
                break;
        }
        ch->spu = on ? ch->spu | bit : ch->spu & ~bit;
    }
    struct ITVoice* v = foreground(ch);
    if (!v) return;
    unsigned voice = voiceIndex(v);
    int fresh = s_keyOn & (1u << voice);
    // the ADSR of a note that already plays only changes if it had one from the start: turning it on or
    // off waits for the next note
    v->spu = fresh ? ch->spu : (ch->spu & ~CMD_ADSR) | (v->spu & CMD_ADSR);
    v->adsrLo = ch->adsrLo;
    v->adsrHi = ch->adsrHi;
    if (fresh || (v->spu & CMD_ADSR)) {
        SPU_VOICES[voice].adsrLo = (v->spu & CMD_ADSR) ? v->adsrLo : 0x000f;
        SPU_VOICES[voice].adsrHi = (v->spu & CMD_ADSR) ? v->adsrHi : 0x0000;
    }
}

static void special(struct ITChannel* ch, int first) {
    if (first && ch->cellParam) ch->special = ch->cellParam;
    unsigned x = ch->special & 15;
    struct ITVoice* v = foreground(ch);
    switch (ch->special >> 4) {
        case 0x3:
            if (first && x < 4) ch->vibWave = x;
            break;
        case 0x4:
            if (first && x < 4) ch->tremWave = x;
            break;
        case 0x5:
            if (first && x < 4) ch->panbWave = x, ch->panbPos = 0;
            break;
        case 0x6:
            if (first && !s_inDelay) s_tickDelay += x;
            break;
        case 0x7:
            if (!first) break;
            if (x < 3) {
                pastNoteAction(ch, x == 0 ? 0 : x + 1);
            } else if (v && x < 7) {
                v->nna = x - 3;
            } else if (v && x < 13) {
                unsigned bit = 1 << ((x - 7) >> 1);
                v->envOn = (x - 7) & 1 ? v->envOn | bit : v->envOn & ~bit;
                const struct ITInstrument* ins = v->instrument;
                const struct ITEnvelope* env = bit == 1 ? &ins->vol : bit == 2 ? &ins->pan : &ins->pitch;
                if (env->count) v->envUsed |= v->envOn & bit;
                ch->envUsed = v->envUsed;
                ch->envOn = v->envOn;
            }
            break;
        case 0x8:
            if (first) setPan(ch, (x * 64 + 7) / 15);
            break;
        case 0x9:
            if (first && x == 1) setPan(ch, SURROUND);
            break;
        case 0xa:
            if (first) ch->highOffset = x;
            break;
        case 0xb:
            if (!first || s_inDelay) break;
            if (x == 0) {
                ch->loopRow = IT_CurrentRow;
            } else if (ch->loopCount == 0) {
                ch->loopCount = x;
                s_loopTo = ch->loopRow;
            } else if (--ch->loopCount) {
                s_loopTo = ch->loopRow;
            } else {
                ch->loopRow = IT_CurrentRow + 1;
            }
            break;
        case 0xc:
            if (v && IT_Tick == (x ? x : 1)) freeVoice(v), ch->ended = ENDED_BY_CUT_EFFECT;
            break;
        case 0xe:
            // the leftmost one counts, SE0 too
            if (first && !s_inDelay && !s_delaySeen) s_patternDelay = x, s_delaySeen = 1;
            break;
        case 0xf:
            if (first) ch->macro = x;
            break;
    }
}

static void retrigger(struct ITChannel* ch, struct ITVoice* v, int first) {
    // released, the SPU's envelope or the way out of a sustain loop is under way, and a key on would undo it
    if (!v || (!v->keyOn && ((v->spu & CMD_ADSR) || (v->sample->flags & 4)))) return;
    unsigned y = ch->retrig & 15;
    if (y == 0) y = 1;
    // counts from the row's note, even if that is a key off
    if (v->fresh || (first && (ch->mask & 1))) {
        ch->retrigCount = y;
        return;
    }
    // what is left from an earlier one still counts, and without that it starts at once
    if (ch->retrigCount && --ch->retrigCount) return;
    ch->retrigCount = y;
    static const int8_t add[16] = {0, -1, -2, -4, -8, -16, 0, 0, 0, 1, 2, 4, 8, 16, 0, 0};
    unsigned x = ch->retrig >> 4;
    int volume = ch->volume + add[x];
    if (x == 6) volume = volume * 2 / 3;
    if (x == 7) volume /= 2;
    if (x == 14) volume = volume * 3 / 2;
    if (x == 15) volume *= 2;
    ch->volume = clamp(volume, 0, 64);
    keyVoice(v, 0);
}

static void tremor(struct ITChannel* ch, struct ITVoice* v) {
    if (!v) return;
    unsigned on = ch->tremor >> 4, off = ch->tremor & 15;
    if (oldEffects()) on++, off++;
    if (on == 0) on = 1;
    if (off == 0) off = 1;
    if (ch->tremorCount == 0) {
        ch->tremorOff = !ch->tremorOff;
        ch->tremorCount = ch->tremorOff ? off : on;
    }
    ch->tremorCount--;
    v->muted = ch->tremorOff;
}

static void effects(struct ITChannel* ch, int first) {
    if (!(ch->mask & 8)) return;
    unsigned p = ch->cellParam;
    struct ITVoice* v = foreground(ch);
    switch (ch->cellEffect) {
        case 1:  // A: speed
            if (first && p) IT_Speed = p;
            break;
        case 2:  // B: jump
            if (!first) break;
            s_jumpOrder = p;
            // a jump wins over a pattern loop on its left, and with a pattern delay over all of them, as the
            // loop is only there the first time around
            s_loopTo = -1;
            break;
        case 3:  // C: break
            if (first) s_breakRow = p;
            break;
        case 4:  // D: volume slide
            if (first && p) ch->volSlide = p;
            volumeSlide(ch, first);
            break;
        case 5:  // E: pitch down
        case 6:  // F: pitch up
            if (first && p) ch->pitchSlide = p;
            if (v) pitchSlide(v, ch->pitchSlide, ch->cellEffect == 6, first);
            break;
        case 7:  // G: tone portamento
        {
            // a slide in the volume column wins the memory they share, but the speed of a pitch slide
            // there isn't the one of this
            const unsigned c = ch->mask & 4 ? ch->cellVolume : 0;
            const int pitch = c >= 105 && c <= 124 && (c - 105) % 10, tone = c >= 194 && c <= 202;
            if (first && p && !tone && (!pitch || portaMemory(ch) != &ch->pitchSlide)) *portaMemory(ch) = p;
            tonePortamento(ch, v, pitch && p ? p : *portaMemory(ch), first);
        } break;
        case 8:   // H: vibrato
        case 21:  // U: fine vibrato
            if (first) {
                if (p >> 4) ch->vibSpeed = p >> 4;
                if (p & 15) ch->vibDepth = p & 15;
            }
            ch->vibFine = ch->cellEffect == 21;
            vibrato(ch, v, ch->vibFine, first);
            break;
        case 9:  // I: tremor
            if (first && p) ch->tremor = p;
            tremor(ch, v);
            break;
        case 10:  // J: arpeggio
            if (first && p) ch->arpeggio = p;
            if (v) {
                unsigned step = IT_Tick % 3;
                v->outSemitone = step == 1 ? (ch->arpeggio >> 4) * 256 : step == 2 ? (ch->arpeggio & 15) * 256 : 0;
            }
            break;
        case 11:  // K: vibrato and volume slide
            if (first && p) ch->volSlide = p;
            volumeSlide(ch, first);
            vibrato(ch, v, ch->vibFine, first);
            break;
        case 12:  // L: tone portamento and volume slide
            if (first && p) ch->volSlide = p;
            volumeSlide(ch, first);
            tonePortamento(ch, v, *portaMemory(ch), first);
            break;
        case 13:  // M: channel volume
            if (first && p <= 64) ch->channelVolume = p;
            break;
        case 14:  // N: channel volume slide
            if (first && p) ch->chanVolSlide = p;
            slide(&ch->channelVolume, ch->chanVolSlide, 64, first);
            break;
        case 16:  // P: pan slide, x to the left, y to the right
            if (first && p) ch->panSlide = p;
            if (ch->notePan <= 64) {
                uint8_t left = 64 - ch->notePan;
                slide(&left, ch->panSlide, 64, first);
                setPan(ch, 64 - left);
            }
            break;
        case 17:  // Q: retrigger
            if (first && p) ch->retrig = p;
            retrigger(ch, v, first);
            break;
        case 18:  // R: tremolo
            if (first) {
                if (p >> 4) ch->tremSpeed = p >> 4;
                if (p & 15) ch->tremDepth = p & 15;
            }
            tremolo(ch, v, first);
            break;
        case 19:
            special(ch, first);
            break;
        case 20:  // T: tempo
            if (first && p) ch->tempoSlide = p;
            p = ch->tempoSlide;
            if (p >= 0x20) {
                if (first) setTempo(p);
            } else if (!first) {
                setTempo((int)IT_Tempo + (p & 0x10 ? (int)(p & 15) : -(int)p));
            }
            break;
        case 22:  // V: global volume
            if (first && p <= 128) IT_GlobalVolume = p;
            break;
        case 23:  // W: global volume slide
            if (first && p) ch->globalSlide = p;
            {
                uint8_t g = IT_GlobalVolume;
                slide(&g, ch->globalSlide, 128, first);
                IT_GlobalVolume = g;
            }
            break;
        case 24:  // X: pan
            if (first) setPan(ch, (p * 64 + 128) / 255);
            break;
        case 25:  // Y: panbrello
            if (first) {
                if (p >> 4) ch->panbSpeed = p >> 4;
                if (p & 15) ch->panbDepth = p & 15;
            }
            panbrello(ch);
            break;
        case 26:  // Z: macro
            if (first) runMacro(ch, p);
            break;
    }
}

// Gives back the voices whose one-shot sample got to its end, or whose hardware release got to silence.
static void freeEndedVoices(void) {
    const uint32_t ended = SPU_ENDX_LOW | ((uint32_t)SPU_ENDX_HIGH << 16);
    for (unsigned i = 0; i < IT_Voices; i++) {
        struct ITVoice* v = &s_voices[i];
        if (!v->active) continue;
        const int oneShot = !(v->sample->flags & 5), released = !v->keyOn && (v->spu & CMD_ADSR);
        if ((oneShot && (ended & (1u << i))) ||
            ((released || (v->tail && !(v->spu & CMD_ADSR))) && SPU_VOICES[i].currentVolume == 0)) {
            freeVoice(v);
        }
    }
}

// The value of an envelope for this tick. Returns whether it moved: one that is switched off stays at the
// last value it had, and does nothing if it never had one.
static int envelopeStep(struct ITVoice* v, unsigned i, const struct ITEnvelope* env, int* value, int* end) {
    if (!((v->envUsed >> i) & 1) || !env->count) return 0;
    const int on = (v->envOn >> i) & 1;
    if (on) v->envHeld[i] = v->envTick[i];
    if (v->envHeld[i] == NO_TICK) return 0;
    *value = envelopeValue(env, v->envHeld[i], end);
    if (on) v->envTick[i] = envelopeAdvance(env, v->envTick[i], v->keyOn);
    return on;
}

// Volume, panning and pitch of a voice for this tick, then its registers.
static void updateVoice(struct ITVoice* v) {
    unsigned voice = voiceIndex(v);
    uint32_t bit = 1u << voice;
    const struct ITInstrument* ins = v->instrument;
    const struct ITSample* s = v->sample;
    if (v->fading) {
        v->fade -= ins->fadeout < 1024 ? ins->fadeout : 1024;
        if (v->fade <= 0) {
            if (!v->released && !v->background) s_channels[v->channel].ended = ENDED_BY_ENVELOPE;
            freeVoice(v);
            return;
        }
    }
    int envVol = 64 * 256, envPan = 0, envPitch = 0, end;
    if (envelopeStep(v, 0, &ins->vol, &envVol, &end) && end && !(ins->vol.flags & 2) &&
        !((ins->vol.flags & 4) && v->keyOn)) {
        if (envVol == 0) {
            if (!v->released && !v->background) s_channels[v->channel].ended = ENDED_BY_ENVELOPE;
            freeVoice(v);
            return;
        }
        v->fading = 1;
    }
    envelopeStep(v, 1, &ins->pan, &envPan, &end);
    envelopeStep(v, 2, &ins->pitch, &envPitch, &end);

    uint32_t vol = clamp(v->volume + v->outVolumeDelta, 0, 64);
    vol = clamp((int)vol + v->volumeSwing * (int)vol / 100, 0, 64);
    if (v->muted) vol = 0;
    vol *= v->channelVolume * s->globalVolume;    // 18 bits
    vol = (vol * ins->globalVolume) >> 7;         // 18
    vol = (vol * IT_GlobalVolume) >> 7;           // 18
    vol = (vol * ((uint32_t)envVol >> 2)) >> 12;  // 18, up to 262144
    vol = (vol * (uint32_t)v->fade) >> 10;        // 18
    vol = (vol >> 4) * s_mixScale >> 12;          // 16384 is the whole voice volume, on one side
    v->level = vol;

    int pan = v->pan, right = 1;
    if (pan == SURROUND) {
        pan = 8192;
        right = -1;
    } else {
        pan = clamp((pan + v->panSwing) * 256 + v->panDelta, 0, 64 * 256);
        if (envPan) pan += envPan * (pan < 8192 ? pan : 16384 - pan) / 8192;
        pan = 8192 + (pan - 8192) * (int)s_header->separation / 128;
    }
    uint32_t left = ((vol >> 1) * (16384 - pan)) >> 13, rightVol = ((vol >> 1) * pan) >> 13;
    left = ((left > 0x3fff ? 0x3fff : left) * s_masterVolume) >> 16;
    rightVol = ((rightVol > 0x3fff ? 0x3fff : rightVol) * s_masterVolume) >> 16;
    if (right < 0) rightVol = (0u - rightVol) & 0x7fff;
    if (s_keyOn & bit) {
        // held until the voice is keyed: raising the volume of the note it cuts would click
        s_pendingVol[voice][0] = left;
        s_pendingVol[voice][1] = rightVol;
    } else {
        SPU_VOICES[voice].volumeLeft = left;
        SPU_VOICES[voice].volumeRight = rightVol;
    }

    int32_t out = linear() ? v->pitch + v->outVibrato / 16 : clamp(v->pitch - v->outVibrato * 4, 1, 0x0fffffff);
    int32_t raise = v->outSemitone + envPitch / 2;
    if (s->vibDepth) {
        // the sample's own vibrato, faded in by its rate
        int d = waveform(s->vibType, v->vibPos) * (int)(v->vibDepth >> 8);
        raise += d / 16;
        v->vibPos += s->vibSpeed;
        unsigned depth = v->vibDepth + s->vibRate;
        v->vibDepth = depth > s->vibDepth * 256u ? s->vibDepth * 256u : depth;
    }
    uint32_t rate = samplePitch(s, out, raise);
    SPU_VOICES[voice].sampleRate = rate;

    if (s->flags & 4) {
        uint32_t moved = rate * s_tickSamples;  // in Q12 sample positions
        if (v->tail == 1) {
            if (v->left <= moved) {
                // written on the next tick, when the voice is in the tail
                v->left = 0;
                v->tail = 3;
            } else {
                v->left -= moved;
            }
        } else if (v->tail == 3) {
            SPU_VOICES[voice].sampleRepeatAddr = (SPU_BASE + s->tailLoopOffset) >> 3;
            v->tail = 2;
        } else if (v->tail == 0) {
            // kept inside the sustain loop, so it doesn't overflow
            v->position += moved;
            while ((v->position >> 12) >= s->headSamples) v->position -= s->loopLength << 12;
        }
    }

    s_noiseMask = (v->spu & CMD_NOISE) ? s_noiseMask | bit : s_noiseMask & ~bit;
    s_reverbMask = (v->spu & CMD_REVERB) ? s_reverbMask | bit : s_reverbMask & ~bit;
    s_pmodMask = (v->spu & CMD_PMOD) && (s_reserved & bit) && voice ? s_pmodMask | bit : s_pmodMask & ~bit;
}

static void writeMasks(void) {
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
        // only the noise clock: the program can have its own use for the other bits
        SPU_CTRL = (SPU_CTRL & ~0x3f00) | (s_spuCtrl & 0x3f00);
        s_writtenCtrl = s_spuCtrl;
    }
}

unsigned IT_Check(const void* song) {
    const struct ITSongHeader* h = (const struct ITSongHeader*)song;
    if (h->magic[0] != 'P' || h->magic[1] != 'S' || h->magic[2] != 'I' || h->magic[3] != 'T') return 0;
    if (h->version != 1 || h->headerSize < sizeof(struct ITSongHeader)) return 0;
    if (h->channels == 0 || h->channels > 64 || h->songLength == 0) return 0;
    // the orders have to be of patterns that exist, and there has to be one to play
    const uint8_t* orders = (const uint8_t*)song + h->ordersOffset;
    int playable = 0;
    for (unsigned i = 0; i < h->songLength; i++) {
        if (orders[i] >= 254) continue;
        if (orders[i] >= h->numPatterns) return 0;
        playable = 1;
    }
    return playable ? h->channels : 0;
}

static int modulated(const struct ITSongHeader* h, unsigned c) {
    return c < 64 && ((h->pmodChannels[c >> 5] >> (c & 31)) & 1);
}

// The voice a channel owns, or NO_VOICE. The pitch modulated channels and their left neighbours each have
// one, in channel order, as the SPU modulates a voice by the one right below it.
static unsigned ownVoice(const struct ITSongHeader* h, unsigned channel) {
    unsigned voice = 0;
    if (!modulated(h, channel) && !modulated(h, channel + 1)) return NO_VOICE;
    for (unsigned c = 0; c < channel; c++) voice += modulated(h, c) || modulated(h, c + 1);
    return voice;
}

unsigned IT_Load(const void* song, const uint8_t* samples, unsigned voices) {
    unsigned channels = IT_Check(song);
    if (!channels) return 0;
    if (voices == 0 || voices > 24) voices = 24;
    for (unsigned c = 0; c < channels; c++) {
        unsigned voice = ownVoice((const struct ITSongHeader*)song, c);
        if (voice != NO_VOICE && voice >= voices) return 0;
    }
    // IT_Poll does nothing until this is set again
    IT_Channels = 0;
    initTables();
    spuInit(0x3800);
    IT_Voices = voices;
    s_song = (const uint8_t*)song;
    s_header = (const struct ITSongHeader*)song;
    s_orders = s_song + s_header->ordersOffset;
    s_patterns = (const struct ITPatternEntry*)(s_song + s_header->patternsOffset);
    s_instruments = (const struct ITInstrument*)(s_song + s_header->instrumentsOffset);
    s_samples = (const struct ITSample*)(s_song + s_header->samplesOffset);
    s_macros = s_header->macrosOffset ? (const struct ITMacros*)(s_song + s_header->macrosOffset) : NULL;
    IT_SongLength = s_header->songLength;
    for (unsigned i = 0; i < 24; i++) spuResetVoice(i);
    __builtin_memset(s_channels, 0, sizeof(s_channels));
    __builtin_memset(s_voices, 0, sizeof(s_voices));
    if (samples && s_header->sampleBytes) spuUploadRAM(SPU_BASE, samples, s_header->sampleBytes);
    s_spuCtrl = 0xc000;
    if (s_header->reverbOffset) {
        static const uint32_t zeroes[64];
        const struct ITReverb* reverb = (const struct ITReverb*)(s_song + s_header->reverbOffset);
        for (uint32_t a = reverb->base * 8; a < 0x80000; a += sizeof(zeroes)) {
            uint32_t left = 0x80000 - a;
            spuUploadRAM(a, (const uint8_t*)zeroes, left < sizeof(zeroes) ? left : sizeof(zeroes));
        }
        volatile uint16_t* regs = (volatile uint16_t*)SPU_REVERB;
        for (unsigned i = 0; i < 32; i++) regs[i] = reverb->regs[i];
        SPU_REVERB_ADDR = reverb->base;
        SPU_REVERB_LEFT = reverb->volLeft;
        SPU_REVERB_RIGHT = reverb->volRight;
        s_spuCtrl |= 0x0080;
    } else {
        SPU_REVERB_LEFT = 0;
        SPU_REVERB_RIGHT = 0;
    }
    s_keyOn = s_keyOff = s_reserved = 0;
    s_reverbMask = s_noiseMask = s_pmodMask = 0;
    s_writtenMasks[0] = s_writtenMasks[1] = s_writtenMasks[2] = 0;
    for (unsigned i = 0; i < channels; i++) {
        struct ITChannel* ch = &s_channels[i];
        ch->voice = NO_VOICE;
        ch->fixedVoice = ownVoice(s_header, i);
        if (ch->fixedVoice != NO_VOICE) s_reserved |= 1u << ch->fixedVoice;
        ch->pan = s_header->channelPan[i] & 127;
        if (ch->pan > 64) ch->pan = SURROUND;
        ch->muted = s_header->channelPan[i] >> 7;
        ch->channelVolume = s_header->channelVolume[i];
        ch->notePan = ch->pan;
        ch->tremorOff = 1;
        ch->target = NO_TARGET;
        ch->adsrLo = 0x000f;
        ch->adsrHi = 0x5fc0;
    }
    // 48 is the tracker's default, and plays a note at the whole voice volume
    s_mixScale = (s_header->mixVolume * 4096u) / 48;
    IT_Speed = s_header->speed;
    IT_Tick = 0;
    IT_GlobalVolume = s_header->globalVolume;
    s_patternDelay = s_inDelay = s_tickDelay = s_delaySeen = 0;
    s_jumpOrder = s_breakRow = s_loopTo = -1;
    s_hblankFraction = 0;
    s_tickRemainder = 0;
    s_random = 0x1234567;
    setTempo(s_header->tempo);
    advanceHblanks();
    IT_CurrentOrder = 0;
    setPosition(0, 0);
    SPU_CTRL = s_spuCtrl;
    s_writtenCtrl = s_spuCtrl;
    IT_Channels = channels;
    return channels;
}

static void nextRow(void) {
    if (s_loopTo >= 0) {
        unsigned row = s_loopTo;
        s_loopTo = s_jumpOrder = s_breakRow = -1;
        // the start can be from an earlier, longer pattern
        if (row < s_rows) {
            setPosition(IT_CurrentOrder, row);
        } else {
            setPosition(IT_CurrentOrder + 1, 0);
        }
    } else if (s_jumpOrder >= 0 || s_breakRow >= 0) {
        unsigned order = s_jumpOrder >= 0 ? (unsigned)s_jumpOrder : IT_CurrentOrder + 1;
        unsigned row = s_breakRow >= 0 ? (unsigned)s_breakRow : 0;
        s_jumpOrder = s_breakRow = -1;
        setPosition(order, row);
    } else if (++IT_CurrentRow >= s_rows) {
        setPosition(IT_CurrentOrder + 1, 0);
    }
}

void IT_Poll(void) {
    if (!IT_Channels) return;
    s_keyOn = 0;
    s_keyOff = 0;
    freeEndedVoices();
    for (unsigned i = 0; i < IT_Voices; i++) {
        struct ITVoice* v = &s_voices[i];
        v->fresh = 0;
        v->outVibrato = 0;
        v->outSemitone = 0;
        v->outVolumeDelta = 0;
        v->muted = 0;
    }
    const int newRow = IT_Tick == 0 && !s_inDelay;
    if (newRow) readRow();
    for (unsigned c = 0; c < IT_Channels; c++) {
        struct ITChannel* ch = &s_channels[c];
        int first = IT_Tick == 0;
        if (newRow) {
            unsigned sd = (ch->mask & 8) && ch->cellEffect == 19 ? (ch->cellParam ? ch->cellParam : ch->special) : 0;
            ch->delay = (sd >> 4) == 0xd ? (sd & 15 ? sd & 15 : 1) : 0;
        }
        // with SDx, the note and the volume column wait
        if (ch->delay ? IT_Tick == ch->delay : newRow) startNote(ch);
        const int column = !ch->delay || IT_Tick >= ch->delay, columnFirst = ch->delay ? IT_Tick == ch->delay : first;
        if (column) volumeColumn(ch, columnFirst);
        effects(ch, first);
        if (column) volumeColumnPitch(ch, columnFirst);
        struct ITVoice* v = foreground(ch);
        if (v) {
            v->volume = ch->volume;
            v->channelVolume = ch->muted ? 0 : ch->channelVolume;
            v->pan = ch->notePan;
            v->panDelta = ch->panDelta;
        }
    }
    // 44100 * 2.5 / tempo output samples per tick, with what is left over going to the next one
    s_tickRemainder += 110250;
    s_tickSamples = s_tickRemainder / IT_Tempo;
    s_tickRemainder %= IT_Tempo;
    for (unsigned i = 0; i < IT_Voices; i++) {
        struct ITVoice* v = &s_voices[i];
        if (!v->active) continue;
        updateVoice(v);
    }
    writeMasks();
    if (s_keyOff) {
        if (s_keyOff & 0xffff) SPU_KEY_OFF_LOW = s_keyOff;
        if (s_keyOff >> 16) SPU_KEY_OFF_HIGH = s_keyOff >> 16;
    }
    if (s_keyOn) {
        // a half with nothing in it is left alone: a sound effect may just have been keyed there
        if (s_keyOn & 0xffff) SPU_KEY_ON_LOW = s_keyOn;
        if (s_keyOn >> 16) SPU_KEY_ON_HIGH = s_keyOn >> 16;
        for (unsigned i = 0; i < IT_Voices; i++) {
            if (!(s_keyOn & (1u << i))) continue;
            SPU_VOICES[i].volumeLeft = s_pendingVol[i][0];
            SPU_VOICES[i].volumeRight = s_pendingVol[i][1];
        }
    }
    advanceHblanks();
    if (++IT_Tick < IT_Speed + s_tickDelay) return;
    IT_Tick = 0;
    if (s_patternDelay) {
        s_patternDelay--;
        s_inDelay = 1;
        return;
    }
    s_inDelay = 0;
    s_tickDelay = 0;
    s_delaySeen = 0;
    nextRow();
}

void IT_SetMusicVolume(uint32_t volume) { s_masterVolume = volume > 65535 ? 65535 : volume; }

void IT_PlaySoundEffect(unsigned voice, unsigned instrument, unsigned note, unsigned volume) {
    if (!IT_Channels || voice < IT_Voices || voice >= 24 || note >= 120) return;
    if (instrument == 0 || instrument > s_header->numInstruments) return;
    const struct ITInstrument* ins = &s_instruments[instrument - 1];
    const struct ITSample* s = noteSample(ins, note);
    if (!s || !s->spuLength) return;
    uint32_t vol = (volume > 64 ? 64 : volume) * s->globalVolume;  // 12 bits
    // The song may have just keyed voices on, let the SPU see that first.
    spuWaitKeys();
    SPU_VOICES[voice].sampleStartAddr = sampleAddress(s, 0, NULL);
    SPU_VOICES[voice].adsrLo = 0x000f;
    SPU_VOICES[voice].adsrHi = 0x0000;
    SPU_VOICES[voice].sampleRate = samplePitch(s, notePitch(s, ins->keymap[note][0]), 0);
    if (voice < 16) {
        SPU_KEY_ON_LOW = 1u << voice;
    } else {
        SPU_KEY_ON_HIGH = 1u << (voice - 16);
    }
    SPU_VOICES[voice].volumeLeft = vol > 4095 ? 0x3fff : vol << 2;
    SPU_VOICES[voice].volumeRight = vol > 4095 ? 0x3fff : vol << 2;
    // And the next IT_Poll or sound effect must not replace this key-on.
    spuWaitKeys();
}

void IT_Silence(void) {
    IT_Channels = 0;
    spuInit(0x3800);
    for (unsigned i = 0; i < 24; i++) spuResetVoice(i);
}
