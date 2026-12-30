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

/**
 * @file itplayer.h
 * @brief An Impulse Tracker module player for the SPU.
 *
 * @details Songs are converted with the itconv tool from PCSX-Redux, which writes
 * two files: the song (patterns, instruments, sample headers), which stays in
 * main RAM while playing, and the samples, which are uploaded to SPU RAM by
 * `IT_Load` and can be freed afterwards.
 *
 * Up to 64 pattern channels share the SPU voices below `IT_Voices`. A note takes
 * a voice when it starts. With New Note Actions, the note it replaces can keep
 * its voice in the background, and when no voice is free the quietest background
 * note is cut for the new one, or the quietest note if there is none. Voices from
 * `IT_Voices` to 23 are left alone while the song plays, and can be used for
 * sound effects with `IT_PlaySoundEffect`.
 */

/**
 * @brief The header of the song file format, version 1.
 *
 * @details All fields are little endian. Offsets are from the start of the file.
 */
struct ITSongHeader {
    char magic[4];  ///< "PSIT"
    uint16_t version;
    uint16_t headerSize;
    uint8_t channels;      ///< pattern channels, 1 to 64
    uint8_t flags;         ///< bit 0 linear slides, bit 1 old effects, bit 2 compatible Gxx
    uint8_t speed;         ///< initial ticks per row
    uint8_t tempo;         ///< initial tempo, a tick is 2.5 / tempo seconds
    uint8_t globalVolume;  ///< 0..128
    uint8_t mixVolume;     ///< 0..128, 48 for a note at full volume to use the whole voice volume
    uint8_t separation;    ///< panning separation, 0..128
    uint8_t reserved;
    uint16_t songLength;
    uint16_t numPatterns;
    uint16_t numInstruments;
    uint16_t numSamples;
    uint32_t sampleBytes;        ///< size of the sample file
    uint32_t ordersOffset;       ///< songLength bytes, pattern numbers; 254 skips to the next order, 255 restarts
    uint32_t patternsOffset;     ///< numPatterns of struct ITPatternEntry
    uint32_t instrumentsOffset;  ///< numInstruments of struct ITInstrument
    uint32_t samplesOffset;      ///< numSamples of struct ITSample
    uint32_t macrosOffset;       ///< struct ITMacros, or 0 for none
    uint32_t reverbOffset;       ///< struct ITReverb, or 0 to leave reverb off
    /**
     * @brief One bit per channel whose notes can be pitch modulated by the
     * channel on its left.
     *
     * @details Each of these channels and its left neighbour own a voice, and
     * their notes have no New Note Actions.
     */
    uint32_t pmodChannels[2];
    uint8_t channelPan[64];     ///< 0..64, 100 surround, bit 7 set for a muted channel
    uint8_t channelVolume[64];  ///< 0..64
    char title[26];
    uint8_t pad[2];
};

/**
 * @brief Where the data of a pattern is.
 *
 * @details Pattern data keeps the Impulse Tracker packing, always with a mask: a
 * channel byte (0 ends the row, otherwise 0x80 plus the channel plus one), the
 * mask (bits 0-3: note, instrument, volume column, effect and parameter follow),
 * then the values. Notes are 0 to 119, 254 for a cut, 255 for a key off, anything
 * else for a fade. Effects are numbered 1 for A to 26 for Z.
 */
struct ITPatternEntry {
    uint32_t offset;
    uint16_t rows;
    uint16_t reserved;
};

/**
 * @brief An envelope.
 */
struct ITEnvelope {
    uint8_t flags;  ///< bit 0 on, bit 1 loop, bit 2 sustain loop, bit 3 carry
    uint8_t count, loopStart, loopEnd, sustainStart, sustainEnd;
    int8_t values[25];  ///< volume 0..64, pan and pitch -32..32
    uint8_t pad;
    uint16_t ticks[25];
};

/**
 * @brief An instrument.
 */
struct ITInstrument {
    uint8_t nna;           ///< 0 cut, 1 continue, 2 note off, 3 note fade
    uint8_t dct;           ///< duplicate check: 0 off, 1 note, 2 sample, 3 instrument
    uint8_t dca;           ///< duplicate action: 0 cut, 1 note off, 2 note fade
    uint8_t globalVolume;  ///< 0..128
    uint16_t fadeout;      ///< subtracted from 1024 per tick once a note fades
    int8_t pitchPanSeparation;
    uint8_t pitchPanCenter;
    uint8_t defaultPan;  ///< 0..64, bit 7 set to keep the channel's panning
    uint8_t randomVolume, randomPan;
    uint8_t pad;
    uint8_t keymap[120][2];  ///< for each note: the note played and the sample, 1-based, 0 for none
    struct ITEnvelope vol, pan, pitch;
    uint8_t pad2[2];
};

/**
 * @brief A sample.
 */
struct ITSample {
    uint32_t spuOffset;   ///< bytes into the sample file
    uint32_t spuLength;   ///< bytes, tail included
    uint32_t length;      ///< samples up to the end, or the loop's if there is one, at the converted rate
    uint32_t loopStart;   ///< samples, at the converted rate; the sustain loop's if there is one
    uint32_t loopLength;  ///< samples; for a ping-pong loop, the unfolded period
    uint32_t c5speed;     ///< Hz of C-5 at the original rate
    /**
     * @brief Where the tail is, in bytes into the sample file.
     *
     * @details With a sustain loop, the sample is stored twice: up to the end of
     * the sustain loop, and from there on, the tail, which a key off makes the
     * voice jump to once it gets to the end of the sustain loop.
     */
    uint32_t tailOffset;
    uint32_t tailLoopOffset;  ///< bytes into the sample file; 0 without a loop, tailOffset if all of the tail loops
    uint32_t headSamples;     ///< samples from spuOffset to the end of the sustain loop as stored
    /**
     * @brief Samples stored per original sample, in Q16.
     *
     * @details The converter lowers the rate of a sample that plays above the
     * SPU's range, and brings its loop to whole ADPCM blocks.
     */
    uint32_t scale;
    uint8_t flags;         ///< bit 0 loop, bit 2 sustain loop
    uint8_t globalVolume;  ///< 0..64
    uint8_t volume;        ///< 0..64
    uint8_t defaultPan;    ///< 0..64, bit 7 set when used
    uint8_t vibSpeed, vibDepth, vibRate, vibType;
};

/**
 * @brief What Zxx does.
 *
 * @details SFx picks one of the first 16 macros for the channel, which Z00 to Z7F
 * run with their parameter; Z80 to ZFF run the 128 others. Each entry is the
 * offset from the start of this structure of a list of commands ending with a 0
 * byte, or 0 for a macro that does nothing. A command is a byte from
 * `ITMacroCommand` followed by its parameter byte; with bit 7 set there is no such
 * byte, and the parameter is Zxx's. They change the channel, for its current note
 * and the ones that follow.
 */
struct ITMacros {
    uint16_t offsets[144];
};

/**
 * @brief The commands of a macro.
 */
enum ITMacroCommand {
    IT_MACRO_NOISE = 1,          ///< 0 to 63 plays noise at this clock (SPU-wide), 64 and up the sample
    IT_MACRO_PMOD = 2,           ///< not 0: pitch modulated by the channel on the left, see pmodChannels
    IT_MACRO_REVERB = 3,         ///< not 0: goes through the reverb unit
    IT_MACRO_REVERB_DEPTH = 4,   ///< reverb output volume, 0 to 127, for the whole song
    IT_MACRO_ADSR = 5,           ///< not 0: hardware ADSR for the notes that follow
    IT_MACRO_ATTACK = 6,         ///< ADSR1 bits 14-8, slowest at 127
    IT_MACRO_DECAY = 7,          ///< ADSR1 bits 7-4, 0 to 15
    IT_MACRO_SUSTAIN_LEVEL = 8,  ///< ADSR1 bits 3-0, 0 to 15
    IT_MACRO_SUSTAIN_RATE = 9,   ///< ADSR2 bits 12-6, slowest at 127
    IT_MACRO_RELEASE = 10,       ///< ADSR2 bits 4-0, 0 to 31
    IT_MACRO_ADSR_MODES = 11,    ///< bit 0 exponential attack, 1 rising sustain, 2 exponential sustain,
                                 ///< 3 exponential release
};

/**
 * @brief The reverb unit's setup.
 *
 * @details It is written once by `IT_Load`, which also clears its work area, from
 * base * 8 to the end of SPU RAM. Samples have to end below it.
 */
struct ITReverb {
    uint16_t regs[32];  ///< 0x1f801dc0 onwards, dAPF1 to vRIN
    uint16_t base;      ///< mBASE, in 8-byte units
    int16_t volLeft, volRight;
    uint16_t reserved;
};

/**
 * @brief The number of SPU voices the song plays on, from 0.
 *
 * @details Like the other values below, this is valid once `IT_Load` returns.
 */
extern unsigned IT_Voices;
extern unsigned IT_Channels;        ///< The number of pattern channels.
extern unsigned IT_SongLength;      ///< The number of entries of the order table.
extern unsigned IT_CurrentOrder;    ///< The index in the order table.
extern unsigned IT_CurrentPattern;  ///< The pattern being played.
extern unsigned IT_CurrentRow;      ///< The row being played.
extern unsigned IT_Speed;           ///< The number of ticks per row.
extern unsigned IT_Tick;            ///< The tick within the row.
extern unsigned IT_Tempo;           ///< The tempo: a tick is 2.5 / tempo seconds.
extern unsigned IT_GlobalVolume;    ///< The song's global volume, 0 to 128.

/**
 * @brief The number of hblanks to wait before the next call to `IT_Poll`.
 *
 * @details It changes from one call to the next, as the fractional part of the
 * tick length is carried over, so read it again after every call.
 */
extern uint32_t IT_hblanks;

/**
 * @brief Checks the song file.
 *
 * @return The number of pattern channels, or 0 if the file isn't a song this
 * player can play.
 */
unsigned IT_Check(const void* song);

/**
 * @brief Loads the song and uploads the samples to SPU RAM, then gets ready to
 * play on voices 0 to `voices` - 1.
 *
 * @details The song has to stay in memory, 4-bytes aligned, while it plays; the
 * samples can be freed once this returns. This resets the SPU and all 24 voices,
 * so sound effects have to be started after it.
 *
 * @param song The song file.
 * @param samples The sample file. If NULL, the samples are considered already
 * uploaded.
 * @param voices How many voices the song gets, 1 to 24.
 * @return The number of pattern channels, or 0 on error, which includes a song
 * whose pitch modulated channels need more voices than it gets. What was playing
 * then goes on.
 */
unsigned IT_Load(const void* song, const uint8_t* samples, unsigned voices);

/**
 * @brief Call this at the rate given by `IT_hblanks` to play.
 */
void IT_Poll(void);

/**
 * @brief Sets the master music volume.
 *
 * @details It is not reset by `IT_Load`.
 *
 * @param volume 0 to 65535. The default is 16384.
 */
void IT_SetMusicVolume(uint32_t volume);

/**
 * @brief Plays a note from the song's instruments on a voice the song doesn't
 * use.
 *
 * @details Envelopes are not played. The call takes about 0.3 ms, most of it
 * waiting for the SPU to see the key-on. An `IT_Poll` in the middle of it can lose
 * a key-on, its own or this one. If `IT_Poll` runs from an interrupt, either mask
 * that interrupt around this call, or make the call from the interrupt's handler.
 *
 * @param voice `IT_Voices` to 23.
 * @param instrument The instrument, 1-based.
 * @param note 0 (C-0) to 119.
 * @param volume 0 to 64. It is not affected by the music volume.
 */
void IT_PlaySoundEffect(unsigned voice, unsigned instrument, unsigned note, unsigned volume);

/**
 * @brief Resets the SPU and silences everything.
 */
void IT_Silence(void);
