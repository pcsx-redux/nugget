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
 * @file xmplayer.h
 * @brief A FastTracker 2 module player for the SPU.
 *
 * @details Songs are converted with the xmconv tool from PCSX-Redux, which writes
 * two files: the song (patterns, instruments, sample headers), which stays in
 * main RAM while playing, and the samples, which are uploaded to SPU RAM by
 * `XM_Load` and can be freed afterwards.
 *
 * Each XM channel plays on the SPU voice with the same number. Voices from
 * `XM_Channels` to 23 are left alone while the song plays, and can be used for
 * sound effects with `XM_PlaySoundEffect`.
 */

/**
 * @brief The header of the song file format, version 1 or 2.
 *
 * @details All fields are little endian. Offsets are from the start of the
 * file. Version 2 adds what the SPU can do and FastTracker 2 cannot say: an
 * exact tick rate, reverb, the hardware ADSR, noise and pitch modulation per
 * sample, and a second, extended effect per cell. A version 1 file plays the
 * same in both.
 */
struct XMSongHeader {
    char magic[4];  ///< "PSXM"
    uint16_t version;
    uint16_t headerSize;
    uint8_t channels;
    uint8_t flags;  ///< bit 0: linear frequency table, otherwise Amiga periods
    uint8_t speed;  ///< initial ticks per row
    uint8_t bpm;    ///< initial tempo
    uint16_t songLength;
    uint16_t restart;
    uint16_t numPatterns;
    uint16_t numInstruments;
    uint16_t numSamples;
    /**
     * @brief 0 for FastTracker 2 Amiga periods, otherwise the offset of
     * ProTracker periods (MOD files).
     *
     * @details The table has 16 rows, finetune -8 to 7, of 36 uint16_t periods
     * times 4, C-1 to B-3 in ProTracker octaves; notes outside that range halve
     * or double the nearest octave, and every period is held to 113..856.
     */
    uint16_t periodTableOffset;
    uint32_t sampleBytes;        ///< size of the sample file
    uint32_t ordersOffset;       ///< songLength bytes, pattern numbers
    uint32_t patternsOffset;     ///< numPatterns of struct XMPatternEntry
    uint32_t instrumentsOffset;  ///< numInstruments of struct XMInstrument
    uint32_t samplesOffset;      ///< numSamples of struct XMSample
    char title[20];
    // version 2 only, headerSize 72
    uint32_t tickRate;      ///< ticks per second in Q16 at the initial bpm, 0 for bpm * 2 / 5; Fxx scales it;
                            ///< a tick is at most 65535 hblanks, about 4 s
    uint32_t reverbOffset;  ///< struct XMReverb, or 0 to leave reverb off
};

/**
 * @brief Version 2: the reverb unit's setup.
 *
 * @details It is written once by `XM_Load`, which also clears its work area,
 * from base * 8 to the end of SPU RAM. Samples have to end below it.
 */
struct XMReverb {
    uint16_t regs[32];  ///< 0x1f801dc0 onwards, dAPF1 to vRIN
    uint16_t base;      ///< mBASE, in 8-byte units
    int16_t volLeft, volRight;
    uint16_t reserved;
};

/**
 * @brief Where the data of a pattern is.
 *
 * @details Pattern data uses the XM packing: a byte with bit 7 set is a mask of
 * which of note, instrument, volume, effect and parameter follow; otherwise that
 * byte is the note, and the four others follow. Version 2: mask bit 5 adds an
 * extended effect after them, one byte for the effect and two for its little
 * endian parameter, played at the row's first tick:
 * - 1, levels: left in the low byte, right in the high byte, 0 to 255. The
 *   channel's volume goes to each side scaled by its level, with no pan law,
 *   until a pan effect (8xx or a volume column Px) sets panning again.
 * - 2, noise clock: 0 to 63, SPUCNT bits 13-8.
 */
struct XMPatternEntry {
    uint32_t offset;
    uint16_t rows;
    uint16_t size;
};

/**
 * @brief The shape of an envelope.
 */
struct XMEnvelope {
    uint8_t count, sustain, loopStart, loopEnd, flags;  ///< flags: bit 0 on, bit 1 sustain, bit 2 loop
};

/**
 * @brief An instrument.
 */
struct XMInstrument {
    uint8_t keymap[96];          ///< sample index for each note, 0xff for none
    uint16_t volPoints[12][2];   ///< tick, value 0..64
    uint16_t panPoints[12][2];   ///< tick, value 0..64
    struct XMEnvelope vol, pan;  ///< 10 bytes
    uint8_t vibType, vibSweep, vibDepth, vibRate;
    uint16_t fadeout;
};

/**
 * @brief A sample.
 */
struct XMSample {
    uint32_t spuOffset;   ///< bytes into the sample file
    uint32_t spuLength;   ///< bytes
    uint32_t length;      ///< samples, at the converted rate
    uint32_t loopStart;   ///< samples, at the converted rate
    uint32_t loopLength;  ///< samples; for a ping-pong loop, the unfolded period
    uint16_t pad;         ///< silent samples written before the start, to align the loop
    /**
     * @brief Bit 0 loop, bit 1 ping-pong, and in version 2 also bits 2 to 5.
     *
     * @details Bit 2 is hardware ADSR from `adsr` (a key off releases it, and
     * the volume envelope and fadeout still apply), bit 3 reverb, bit 4 noise
     * instead of the sample, and bit 5 pitch modulated by the voice below.
     */
    uint8_t flags;
    uint8_t rateShift;  ///< the sample was resampled to 1 / (1 << rateShift) of its rate
    uint8_t volume;     ///< 0..64
    int8_t finetune;
    uint8_t pan;
    int8_t relnote;
    uint32_t adsr;  ///< version 2: ADSR1 in the low half, ADSR2 in the high half; 0 in version 1
};

/**
 * @brief The number of channels, which are the SPU voices from 0.
 *
 * @details Like the other values below, this is valid once `XM_Load` returns.
 */
extern unsigned XM_Channels;
extern unsigned XM_SongLength;      ///< The number of entries of the order table.
extern unsigned XM_CurrentOrder;    ///< The index in the order table.
extern unsigned XM_CurrentPattern;  ///< The pattern being played.
extern unsigned XM_CurrentRow;      ///< The row being played.
extern unsigned XM_Speed;           ///< The number of ticks per row.
extern unsigned XM_Tick;            ///< The tick within the row.
extern unsigned XM_BPM;             ///< The tempo.
extern unsigned XM_GlobalVolume;    ///< The volume that the song itself sets, 0 to 64.

/**
 * @brief Number of hblanks to wait before the next call to XM_Poll.
 *
 * @details It changes from one call to the next, as the fractional part of the
 * tick length is carried over, so read it again after every call.
 */
extern uint32_t XM_hblanks;

/**
 * @brief Checks the song file.
 *
 * @return The number of channels, or 0 if the file isn't a song this player can
 * play.
 */
unsigned XM_Check(const void* song);

/**
 * @brief Loads the song and uploads the samples to SPU RAM, then gets ready to
 * play.
 *
 * @details This resets the SPU and all 24 voices, so sound effects have to be
 * started after it. The upload writes SPU RAM from 0x1010, for exactly
 * sampleBytes; a version 2 reverb block also clears SPU RAM from its base to
 * the end. CD audio is turned off, by XM_Silence too, except in a psyqo program,
 * where it stays as it is.
 *
 * @param song The song. It has to stay in memory, 4-bytes aligned, while it
 * plays.
 * @param samples The samples, which can be freed once this returns. If NULL,
 * they are considered already uploaded.
 * @return The number of channels, or 0 on error.
 */
unsigned XM_Load(const void* song, const uint8_t* samples);

/**
 * @brief `XM_Load` for a program that runs the SPU itself.
 *
 * @details Nothing outside the song's own voices is touched, not even by
 * `XM_Poll`. The program keeps SPU_CTRL (it has to be on), the main volume and
 * the reverb unit, and keeps its own sounds off voices 0 to XM_Channels - 1.
 * The song's reverb setup and its reverb, noise and pitch modulation flags are
 * ignored.
 *
 * The SPU looks at the key registers once every 1536 cycles, and only finds the
 * last write to each of the two. The song writes the low ones, for voices 0 to
 * 15, and the high ones only if it has more than 16 channels. When the program
 * keys a voice in a half the song writes, it has to call spuWaitKeys() of
 * common/hardware/spuinit.h before and after, with no `XM_Poll` in between.
 *
 * @param song The song, as for `XM_Load`.
 * @param samples The samples, as for `XM_Load`.
 * @param spuAddress Where the samples go in SPU RAM, a multiple of 16, for
 * exactly sampleBytes.
 * @return The number of channels, or 0 on error.
 */
unsigned XM_LoadShared(const void* song, const uint8_t* samples, uint32_t spuAddress);

/**
 * @brief The playing song has been copied to another place in memory, 4-bytes
 * aligned: carry on from there.
 *
 * @details No XM_Poll may run between the copy and this call. The old copy can
 * be freed afterwards.
 */
void XM_Relocate(const void* song);

/**
 * @brief Call this at the rate given by XM_hblanks to play.
 */
void XM_Poll(void);

/**
 * @brief Master music volume, 0 to 65535, defaults to 16384.
 *
 * @details Not reset by XM_Load.
 */
void XM_SetMusicVolume(uint32_t volume);

/**
 * @brief Plays a note from the song's instruments on a voice the song doesn't
 * use.
 *
 * @details Takes about 0.3 ms, most of it waiting for the SPU to see the
 * key-on. An `XM_Poll` in the middle of it can lose a key-on, its own or this
 * one. If `XM_Poll` runs from an interrupt, either mask that interrupt around
 * this call, or make the call from the interrupt's handler.
 *
 * @param voice The SPU voice, from `XM_Channels` to 23.
 * @param instrument The instrument, 1-based.
 * @param note The note, 1 (C-0) to 96.
 * @param volume The volume, 0 to 64. It is not affected by the music volume.
 */
void XM_PlaySoundEffect(unsigned voice, unsigned instrument, unsigned note, unsigned volume);

/**
 * @brief Resets the SPU and silences everything; after XM_LoadShared, only the
 * song's voices.
 */
void XM_Silence(void);
