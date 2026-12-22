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

// The real player, built into the test so its state can be set up. cester
// includes this file again to register the tests, hence the guard.
#ifndef SPDPLAYER_STATE_PLAYER
#define SPDPLAYER_STATE_PLAYER
#include "common/syscalls/syscalls.h"
#include "players/spdplayer/spdplayer.c"
#endif

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
    // One sample, a silent looped block, and a song tick that keys voices 0
    // and 17 on, built in memory.
    static uint8_t s_silence[64] __attribute__((aligned(4)));

    static void setUp() {
        SPD_Silence();
        for (unsigned i = 0; i < 4; i++) s_silence[i * 16 + 1] = 7;
        SPUUpload(0x1010, s_silence, sizeof(s_silence));
        SPUUnMute();
        SPD_SampleCount = 1;
        s_samples[0].spuAddr = 0x1010 >> 3;
        s_samples[0].length = sizeof(s_silence) >> 3;
        for (unsigned v = 0; v < 24; v++) {
            SPU_VOICES[v].sampleStartAddr = 0x1010 >> 3;
            SPU_VOICES[v].sampleRate = 0x1000;
            SPU_VOICES[v].adsrLo = 0x000f;
            SPU_VOICES[v].adsrHi = 0;
        }
    }

    // Keys every voice off and waits for all of them to be silent. A voice
    // doesn't see a key-off within four samples of its key-on.
    static void silenceVoices() {
        for (unsigned i = 0; i < 4; i++) spuWaitKeys();
        SPU_KEY_OFF_LOW = 0xffff;
        SPU_KEY_OFF_HIGH = 0xffff;
        for (unsigned i = 0; i < 2048; i++) spuWaitKeys();
    }

    static uint32_t playingVoices() {
        for (unsigned i = 0; i < 8; i++) spuWaitKeys();
        uint32_t playing = 0;
        for (unsigned v = 0; v < 24; v++) {
            if (SPU_VOICES[v].currentVolume != 0) playing |= 1 << v;
        }
        return playing;
    }
)

CESTER_TEST(spdplayer_sound_effects_in_a_row, test_instance,
    // Sound effects right before and after a tick that keys two of the song's
    // voices on: all of them play, the song's and the effects'.
    static const uint32_t tick[] = {
        (PKT_REG_WRITE << 24) | 2, 0x01880001, 0x018a0002,
        (PKT_WAIT << 24) | 1, 1,
    };
    setUp();
    unsigned lost = 0;
    for (unsigned run = 0; run < 16; run++) {
        silenceVoices();
        uint32_t before = playingVoices();
        cester_assert_uint_eq(0, before);
        s_stream = tick;
        SPD_PlaySoundEffect(10, 0, 0x1000, 0x1000);
        SPD_Poll();
        SPD_PlaySoundEffect(11, 0, 0x1000, 0x1000);
        SPD_PlaySoundEffect(12, 0, 0x1000, 0x1000);
        SPD_PlaySoundEffect(20, 0, 0x1000, 0x1000);
        SPD_PlaySoundEffect(21, 0, 0x1000, 0x1000);
        uint32_t playing = playingVoices();
        if (playing != 0x321c01) lost++;
        if (playing != 0x321c01) ramsyscall_printf("sound_effects_in_a_row: run %u, voices %x\n", run, playing);
    }
    cester_assert_uint_eq(0, lost);
)
