/*

MIT License

Copyright (c) 2021 PCSX-Redux authors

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
 * @file modplayer.h
 * @brief A player for MOD files converted with modconv.
 */

/**
 * @brief The number of channels, which are the SPU voices from 0.
 *
 * @details Like the other values below, this is valid once `MOD_Load` returns.
 * Unless specified, consider them read only, but modifying them might be doable
 * if you know what you are doing.
 */
extern unsigned MOD_Channels;
extern unsigned MOD_SongLength;      ///< The number of entries of the order table.
extern unsigned MOD_CurrentOrder;    ///< The index in the order table of the row that comes next.
extern unsigned MOD_CurrentPattern;  ///< The pattern of the row that comes next.
extern unsigned MOD_CurrentRow;      ///< The row that comes next, 0 to 63. `MOD_Poll` moves on as it starts a row.
extern unsigned MOD_Speed;           ///< The number of ticks per row.
extern unsigned MOD_Tick;            ///< The tick within the row.
extern unsigned MOD_BPM;             ///< The tempo.
extern unsigned MOD_LoopStart;       ///< The row that a pattern loop goes back to.
extern unsigned MOD_LoopCount;
extern uint8_t MOD_PatternDelay;

/**
 * @brief A pointer to the row that's being played, in the module's data.
 *
 * @details Used for decoding. The number of relevant bytes for a row is 4 *
 * MOD_Channels.
 */
extern const uint8_t* MOD_RowPointer;

/**
 * @brief Whether the next `MOD_Poll` changes the row to `MOD_NextRow`.
 *
 * @details This one and the next three are fine to change outside of
 * `MOD_Poll`. If you need an immediate row / pattern change, also set
 * `MOD_Tick` to `MOD_Speed`.
 */
extern int MOD_ChangeRowNextTick;

/**
 * @brief Whether the next `MOD_Poll` changes the order to `MOD_NextOrder`.
 */
extern int MOD_ChangeOrderNextTick;
extern unsigned MOD_NextRow;    ///< A row from 0 to 63.
extern unsigned MOD_NextOrder;  ///< An index in the order table.

/**
 * @brief This can be used to decode MOD_RowPointer.
 */
extern const uint16_t MOD_PeriodTable[];

// Internal HIT file structure, but conformant to
// http://www.aes.id.au/modformat.html
struct MODFileFormat;

/**
 * @brief Checks a module.
 *
 * @param module The module.
 * @return The number of channels of this module, or 0 if the module is invalid,
 * or has more channels than the SPU's 24 voices.
 */
unsigned MOD_Check(const struct MODFileFormat* module);

/**
 * @brief Loads the specified module and gets it ready for playback.
 *
 * @details Will also setup the SPU. This turns CD audio off, except in a psyqo
 * program, where it stays as it is. The same goes for MOD_LoadEx and
 * MOD_Silence.
 *
 * @param module The module. The pointer has to be aligned to a 4-bytes
 * boundary.
 * @return The number of bytes needed if relocation is desired, or 0 if the
 * module is invalid.
 */
uint32_t MOD_Load(const struct MODFileFormat* module);

/**
 * @brief Loads the specified module, with its samples in a separate file, and
 * gets it ready for playback.
 *
 * @details Will also setup the SPU. This call is meant to be used with the
 * separate .smp file, which the new modconv.exe tool can generate. No
 * relocation is needed, and the sampleData pointer can be freed after
 * this call.
 *
 * @param module The module. The pointer has to be aligned to a 4-bytes
 * boundary.
 * @param sampleData The samples, aligned the same way. If NULL, the function
 * considers the samples are already loaded in the SPU.
 * @return The number of channels from the module, or 0 if the module is
 * invalid.
 */
unsigned MOD_LoadEx(const struct MODFileFormat* module, const uint8_t* sampleData);

/**
 * @brief Call this function periodically to play sound.
 *
 * @details The frequency at which this is called will determine the actual
 * playback speed of the module. Most modules will not change the default tempo,
 * which requires calling MOD_Poll 50 times per second, or exactly the vertical
 * refresh rate in PAL. Preferably call this from timer1's IRQ however, and look
 * up MOD_hblanks to decide of the next target value to use. To pause or stop
 * playback, stop calling this function. The internal player doesn't need
 * any sort of cleanup, and switching to another song only requires calling
 * MOD_Load with a new file.
 */
void MOD_Poll();

// New APIs from the original code from there on.

/**
 * @brief Whether each channel plays on one side only, as on the original
 * Amiga's Paula chip.
 *
 * @details Defaults to 0, where the volume settings are monaural.
 */
extern int MOD_Stereo;

/**
 * @brief Indicates the number of hblank ticks to wait before calling MOD_Poll.
 *
 * @details This value may or may not change after a call to MOD_Poll, if the
 * track requested a tempo change.
 */
extern uint32_t MOD_hblanks;

/**
 * @brief Scales every voice's sample rate, in 4.12 fixed point.
 *
 * @details Defaults to 4096 (1.0). Set it when the module's samples were
 * resampled from the rate the module was authored for, e.g. 2731 for samples
 * stored at 2/3 of their original rate.
 */
extern uint32_t MOD_SampleRateScale;

/**
 * @brief Moves the module that `MOD_Load` loaded to another buffer.
 *
 * @details It is possible to reclaim memory from the initial call to
 * `MOD_Load`, in case the module was loaded from an external source. The number
 * of bytes needed for the player will be returned by `MOD_Load`. Call this with
 * a new memory buffer that has at least this many bytes. Caller is responsible
 * for managing the memory. No `MOD_Poll` may run during the call.
 *
 * It is fine to reuse the same buffer as the original input, if you wish to
 * realloc it after relocating it, provided your realloc implementation
 * guarantees that the shrunk buffer will remain at the same location. For
 * example, this pseudo-code is valid:
 *
 * @code
 * bool load_mod_file(File mod_file) {
 *   void * buffer = malloc(file_size(mod_file));
 *   readfile(mod_file, buffer);
 *   uint32_t size = MOD_Load(buffer);
 *   if (size == 0) {
 *     free(buffer);
 *     return false;
 *   }
 *   MOD_Relocate(buffer);
 *   void * newbuffer = realloc(buffer, size);
 *   if (newbuffer != buffer) {
 *     free(newbuffer);
 *     return false;
 *   }
 *   return true;
 * }
 * @endcode
 *
 * @param buffer The new buffer.
 */
void MOD_Relocate(uint8_t* buffer);

/**
 * @brief Set MOD Volume to musicVolume, where musicVolume is between 0 and
 * 65535.
 *
 * @details Defaults to 16384, and won't be reset by a subsequent MOD_Load, as
 * it behaves as a master music volume throughout the lifetime of the app.
 */
void MOD_SetMusicVolume(uint32_t musicVolume);

/**
 * @brief Plays an arbitrary note from the MOD's samples bank.
 *
 * @details The volume will always be centered, so the sample will be monaural.
 * It will be affected by the music volume as set by `MOD_SetMusicVolume`. You
 * can simulate KeyOff by setting the volume of the voice to 0.
 *
 * This waits about 0.15 ms for the SPU to see the key ons that came before,
 * then writes its own. A `MOD_Poll` in the middle of it can lose a key on, its
 * own or this one. If `MOD_Poll` runs from an interrupt, either mask that
 * interrupt around this call, or make the call from the interrupt's handler.
 * The same goes for `MOD_PlaySoundEffect`.
 *
 * @param voiceID The SPU voice, 0 to 23, ideally not below `MOD_Channels`.
 * @param sampleID The sample.
 * @param note The note, 0 to 35: three octaves of the normal 12-notes, C, C#,
 * D, ... scale.
 * @param volume The volume, 0 to 63.
 */
void MOD_PlayNote(unsigned voiceID, unsigned sampleID, unsigned note, int16_t volume);

/**
 * @brief Plays a sound effect.
 *
 * @details As opposed to `MOD_PlayNote`, the volume won't be affected by the
 * global volume setting.
 *
 * @param channel The SPU voice, 0 to 23, ideally not below `MOD_Channels`.
 * @param sampleID The sample.
 * @param note The note, as for `MOD_PlayNote`.
 * @param volume 0 == mute, 63 == a quarter of the SPU's max voice volume, as
 * loud as `MOD_PlayNote` at the default music volume.
 */
void MOD_PlaySoundEffect(unsigned channel, unsigned sampleID, unsigned note, int16_t volume);

/**
 * @brief Resets the SPU and silences everything.
 */
void MOD_Silence();

/**
 * @brief The current volume of a channel, for visualizers.
 *
 * @details It is as set by the sample, Cxx and the volume slides; tremolo is
 * not included. It goes from 0 to 63, except that C40 sets it to 64.
 *
 * @param channel The channel. Has to be below `MOD_Channels`, which is not
 * checked.
 */
unsigned MOD_GetChannelVolume(unsigned channel);

/**
 * @brief A count of the notes of a channel, for visualizers.
 *
 * @details It goes up by one, modulo 256, each time the player keys on the
 * channel's voice, so compare it to the previous value.
 *
 * @param channel The channel. Has to be below `MOD_Channels`, which is not
 * checked.
 */
unsigned MOD_GetChannelKeyOns(unsigned channel);
