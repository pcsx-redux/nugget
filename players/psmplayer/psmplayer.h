/*

MIT License

Copyright (c) 2025 PCSX-Redux authors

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

// PSM Player - Real-time MIDI playback via PSM event stream + VAB instrument bank
//
// Usage:
//   1. PSM_LoadBank(vabData, vabSize)  - parse VAB, DMA samples to SPU RAM
//   2. PSM_LoadSong(psmData, psmSize)  - parse PSM header, point to event array
//   3. Poll with hblank timer using PSM_hblanks interval
//   4. PSM_Poll() each tick to advance playback
//
// The player allocates voices 0 through (PSM_voiceCount-1) for music.
// Voices from PSM_voiceCount up are available for sound effects. The SPU looks at
// the key on registers once every 1536 cycles, and only finds the last write to
// each of the two. A program that keys on a voice below 16 has to call
// spuWaitKeys() of common/hardware/spuinit.h before and after, with no PSM_Poll in
// between. For voices 16 and up, this is only needed if PSM_voiceCount is over 16.

// Number of hblank ticks to wait before the next PSM_Poll() call. It
// changes from one call to the next, as the fraction of an hblank is
// carried over, so read it again after every call. It can be 0 when the
// song ticks faster than the hblank.
extern uint32_t PSM_hblanks;

// Maximum voices used for music playback (default 16, set before PSM_LoadSong).
extern unsigned PSM_voiceCount;

// Current event index (read-only, for display/debugging).
extern uint32_t PSM_currentEvent;

// Total event count in current song.
extern uint32_t PSM_eventCount;

// 1 if playback is active, 0 if stopped/finished.
extern int PSM_playing;

// Load a combined VAB file (VH header + VB sample body in one buffer).
// Parses the header, program/tone tables, and DMA uploads all VAG
// sample data to SPU RAM starting at 0x1010.
// Returns the number of programs, or 0 on failure.
unsigned PSM_LoadBank(const void* vabData, uint32_t vabSize);

// Load a VAB with separate VH (header) and VB (sample body) buffers.
// The VB buffer contains only the raw concatenated VAG ADPCM data and
// can be freed after this call returns - it is DMA'd to SPU RAM during
// loading. If vbData is NULL, samples are assumed to already be in SPU
// RAM (e.g. from a previous call).
// Returns the number of programs, or 0 on failure.
unsigned PSM_LoadBankEx(const void* vhData, uint32_t vhSize, const void* vbData, uint32_t vbSize);

// Load a PSM event stream for playback. Must be called after PSM_LoadBank.
// Notes still held by a song that was playing are released.
// Returns the event count, or 0 on failure.
uint32_t PSM_LoadSong(const void* psmData, uint32_t psmSize);

// Advance playback by one tick. Call this at the rate indicated by PSM_hblanks.
void PSM_Poll(void);

// Stop all playback and silence all voices. The bank stays loaded, so
// PSM_LoadSong can follow. Clears the reverb work area again, like the
// bank loading does.
void PSM_Silence(void);

// Notifications for the program playing the song. PSM_Poll queues them as it
// reaches them; drain the queue from the main loop, e.g. once per frame.
//   PSM_NOTIFY_USER: a USER event from the song. tag is the event's user tag,
//                    data its payload.
//   PSM_NOTIFY_NOTE: a NOTE_ON on a channel set in PSM_noteMirrorMask. tag is
//                    the MIDI channel, data is note | (velocity << 8).
#define PSM_NOTIFY_USER 0
#define PSM_NOTIFY_NOTE 1

struct PSM_Notify {
    uint8_t kind;
    uint8_t tag;
    uint32_t data;
};

// Bit n set: NOTE_ONs on MIDI channel n (0-15) are also queued. Default 0.
extern uint16_t PSM_noteMirrorMask;

// Notifications lost because the queue was full.
extern uint32_t PSM_notifyDropped;

// Pops the oldest notification into *out. Returns 1, or 0 if there is none.
int PSM_PopNotify(struct PSM_Notify* out);
