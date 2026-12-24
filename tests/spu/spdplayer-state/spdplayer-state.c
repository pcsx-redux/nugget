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

    // Lines per second of the console and the video mode the test runs on.
    static uint32_t hblankRate() {
        int palConsole = *((const char *)0xbfc7ff52) == 'E';
        int pal = (GPU_STATUS & 0x00100000) != 0;
        return pal ? (palConsole ? 15625 : 15769) : (palConsole ? 15607 : 15734);
    }

    // The magic, then the packets of a song.
    static uint32_t s_song[64];
    static unsigned s_words;

    static void startSong() {
        __builtin_memcpy(s_song, s_magic, 16);
        s_words = 4;
    }

    static unsigned packet(unsigned type, unsigned length, uint32_t a, uint32_t b, uint32_t c) {
        unsigned start = s_words;
        s_song[s_words++] = (type << 24) | length;
        if (length > 0) s_song[s_words++] = a;
        if (length > 1) s_song[s_words++] = b;
        if (length > 2) s_song[s_words++] = c;
        return start;
    }

    // An order table of one looping pattern, and its header, which has to be
    // pointed at the pattern's stream once that is written.
    static void oneOrder() {
        packet(PKT_ORDER_TABLE, 3, 1, 0, 0);
        packet(PKT_PATTERN_HDR, 1, 0, 0, 0);
    }

    static void patternStartsHere() { s_song[s_words - 1] = s_words * 4; }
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

CESTER_TEST(spdplayer_play_after_silence, test_instance,
    // SPD_Silence stops the song, not the SPU: SPD_Seek starts it again,
    // unmuted, SPUCNT bit 14.
    startSong();
    oneOrder();
    patternStartsHere();
    packet(PKT_REG_WRITE, 1, 0x00041000, 0, 0);
    packet(PKT_WAIT, 1, 10, 0, 0);
    packet(PKT_END_PATTERN, 0, 0, 0, 0);
    unsigned voices = SPD_Load(s_song, s_words * 4);
    SPD_Silence();
    SPD_Seek(0);
    SPD_Poll();
    uint16_t ctrl = SPU_CTRL, rate = SPU_VOICES[0].sampleRate;
    ramsyscall_printf("play_after_silence: %u voices, SPUCNT %04x, rate %04x\n", voices, ctrl, rate);
    cester_assert_uint_eq(24, voices);
    cester_assert_uint_eq(0x1000, rate);
    cester_assert_uint_eq(0xc000, ctrl);
)

CESTER_TEST(spdplayer_master_volume, test_instance,
    // The main volume registers take 0 to 3fff; from 4000 they are negative,
    // and from 8000 they sweep.
    static const uint32_t set[5] = {0, 0x1234, 0x3fff, 0x4000, 65535};
    static const uint16_t expected[5] = {0, 0x1234, 0x3fff, 0x3fff, 0x3fff};
    for (unsigned i = 0; i < 5; i++) {
        SPD_SetMasterVolume(set[i]);
        uint16_t left = SPU_VOL_MAIN_LEFT, right = SPU_VOL_MAIN_RIGHT;
        ramsyscall_printf("master_volume: %u writes %04x %04x\n", set[i], left, right);
        cester_assert_uint_eq(expected[i], left);
        cester_assert_uint_eq(expected[i], right);
    }
    SPD_SetMasterVolume(0x3800);
)

CESTER_TEST(spdplayer_starting_rate, test_instance,
    // 50 Hz in the header, and 100 Hz from inside the pattern: the song starts
    // at 50, plays on at 100, and selecting the subsong again starts at 50.
    startSong();
    packet(PKT_TICK_RATE, 1, 50 << 16, 0, 0);
    oneOrder();
    patternStartsHere();
    packet(PKT_WAIT, 1, 2, 0, 0);
    packet(PKT_TICK_RATE, 1, 100 << 16, 0, 0);
    packet(PKT_WAIT, 1, 2, 0, 0);
    packet(PKT_END_PATTERN, 0, 0, 0, 0);
    SPD_Load(s_song, s_words * 4);
    uint32_t loaded = SPD_hblanks;
    SPD_Poll();
    uint32_t first = SPD_hblanks;
    SPD_Poll();
    SPD_Poll();
    uint32_t later = SPD_hblanks;
    SPD_SelectSubsong(0);
    uint32_t selected = SPD_hblanks;
    uint32_t at50 = hblankRate() / 50, at100 = hblankRate() / 100;
    ramsyscall_printf("starting_rate: %u, %u, %u, then %u\n", loaded, first, later, selected);
    cester_assert_uint_eq(at50, loaded);
    cester_assert_uint_eq(at50, first);
    cester_assert_uint_eq(at100, later);
    cester_assert_uint_eq(at50, selected);
)

CESTER_TEST(spdplayer_rate_after_patterns, test_instance,
    // The format doesn't rely on the packets' order: a rate after the pattern
    // is as good as one before it, and the last of them counts.
    startSong();
    packet(PKT_TICK_RATE, 1, 60 << 16, 0, 0);
    oneOrder();
    patternStartsHere();
    packet(PKT_WAIT, 1, 2, 0, 0);
    packet(PKT_TICK_RATE, 1, 100 << 16, 0, 0);
    packet(PKT_END_PATTERN, 0, 0, 0, 0);
    packet(PKT_TICK_RATE, 1, 50 << 16, 0, 0);
    SPD_Load(s_song, s_words * 4);
    uint32_t loaded = SPD_hblanks, at50 = hblankRate() / 50;
    ramsyscall_printf("rate_after_patterns: %u\n", loaded);
    cester_assert_uint_eq(at50, loaded);
)

CESTER_TEST(spdplayer_rate_in_pattern_only, test_instance,
    // With no rate anywhere else, the song starts at the first one in its
    // patterns; with none at all, at 50 Hz, the format's default.
    startSong();
    oneOrder();
    patternStartsHere();
    packet(PKT_TICK_RATE, 1, 100 << 16, 0, 0);
    packet(PKT_WAIT, 1, 2, 0, 0);
    packet(PKT_TICK_RATE, 1, 200 << 16, 0, 0);
    packet(PKT_WAIT, 1, 2, 0, 0);
    packet(PKT_END_PATTERN, 0, 0, 0, 0);
    SPD_Load(s_song, s_words * 4);
    uint32_t loaded = SPD_hblanks, at100 = hblankRate() / 100;
    startSong();
    oneOrder();
    patternStartsHere();
    packet(PKT_WAIT, 1, 2, 0, 0);
    packet(PKT_END_PATTERN, 0, 0, 0, 0);
    SPD_Load(s_song, s_words * 4);
    uint32_t none = SPD_hblanks, at50 = hblankRate() / 50;
    ramsyscall_printf("rate_in_pattern_only: %u, without any %u\n", loaded, none);
    cester_assert_uint_eq(at100, loaded);
    cester_assert_uint_eq(at50, none);
)

CESTER_TEST(spdplayer_flat_stream, test_instance,
    // A file without an order table is one stream, played from its first
    // packet to the end of the file.
    startSong();
    packet(PKT_TICK_RATE, 1, 60 << 16, 0, 0);
    packet(PKT_REG_WRITE, 1, 0x00041000, 0, 0);
    packet(PKT_WAIT, 1, 2, 0, 0);
    packet(PKT_TICK_RATE, 1, 100 << 16, 0, 0);
    packet(PKT_REG_WRITE, 1, 0x00040800, 0, 0);
    // Not part of the file: what follows it in memory.
    unsigned size = s_words * 4;
    packet(PKT_REG_WRITE, 1, 0x00042000, 0, 0);
    packet(PKT_WAIT, 1, 1000, 0, 0);
    unsigned voices = SPD_Load(s_song, size);
    uint32_t loaded = SPD_hblanks, at60 = hblankRate() / 60;
    SPD_Poll();
    uint16_t first = SPU_VOICES[0].sampleRate;
    SPD_Poll();
    SPD_Poll();
    SPD_Poll();
    uint16_t last = SPU_VOICES[0].sampleRate;
    ramsyscall_printf("flat_stream: %u voices, %u hblanks, rates %04x %04x\n", voices, loaded, first, last);
    cester_assert_uint_eq(24, voices);
    cester_assert_uint_eq(at60, loaded);
    cester_assert_uint_eq(0x1000, first);
    cester_assert_uint_eq(0x0800, last);
)
