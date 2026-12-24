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

// The real player, built into the test so its state can be read back. cester
// includes this file again to register the tests, hence the guard.
#ifndef PSMPLAYER_STATE_PLAYER
#define PSMPLAYER_STATE_PLAYER
#include "common/hardware/spuupload.h"
#include "common/syscalls/syscalls.h"
// Counts the bytes the player uploads to SPU RAM below the reverb work area.
static uint32_t s_uploaded = 0;
static void uploadCounted(uint32_t spuAddr, const uint8_t* data, uint32_t size) {
    if (spuAddr < 0x60000) s_uploaded += size;
    spuUploadRAM(spuAddr, data, size);
}
#define spuUploadRAM uploadCounted
#include "players/psmplayer/psmplayer.c"
#undef spuUploadRAM
#endif

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
    // A bank of one program with two tones, both a looped silent sample of 64
    // bytes, and a song, built in memory. Tone 0 plays the first sample and
    // tone 1 the second.
    enum { TONES = 32 + 128 * 16, SIZES = TONES + 16 * 32, BODY = SIZES + 512, BANK_SIZE = BODY + 128 };
    static uint8_t s_bank[BANK_SIZE] __attribute__((aligned(4)));
    static uint32_t s_song[4 + 2 * 16];
    static unsigned s_count;

    // firstVag is the number of the first sample: 1 in a standard VAB, whose
    // size entry 0 is empty, and 0 in the ones midi2psm writes.
    static void loadBank(unsigned firstVag) {
        __builtin_memset(s_bank, 0, sizeof(s_bank));
        struct VabHdr *h = (struct VabHdr *)s_bank;
        h->magic[0] = 'p'; h->magic[1] = 'B'; h->magic[2] = 'A'; h->magic[3] = 'V';
        h->version = 7;
        h->numPrograms = 1;
        h->numTones = 2;
        h->numVags = 2;
        struct VagAtr *tone = (struct VagAtr *)(s_bank + TONES);
        uint16_t *sizes = (uint16_t *)(s_bank + SIZES);
        for (unsigned i = 0; i < 2; i++) {
            tone[i].vol = 127;
            tone[i].pan = 64;
            tone[i].center = 60;
            tone[i].max = 127;
            tone[i].adsr1 = 0x000f;
            tone[i].vag = firstVag + i;
            sizes[firstVag + i] = 64 >> 3;
            s_bank[BODY + i * 64 + 1] = 4;
            s_bank[BODY + i * 64 + 49] = 3;
        }
        s_uploaded = 0;
        PSM_LoadBank(s_bank, sizeof(s_bank));
    }

    static void startSong(uint32_t tickRate) {
        s_song[0] = 0x004d5350;
        s_song[1] = 1;
        s_song[2] = tickRate;
        s_count = 0;
    }

    static void event(unsigned delta, unsigned type, unsigned channel, uint32_t data) {
        s_song[4 + s_count * 2] = delta | (type << 16) | (channel << 24);
        s_song[5 + s_count * 2] = data;
        s_count++;
    }

    static void noteOn(unsigned delta, unsigned channel, unsigned note, unsigned tone) {
        event(delta, PSM_NOTE_ON, channel, note | (127 << 8) | (tone << 24));
    }

    static uint32_t loadSong() {
        s_song[3] = s_count;
        return PSM_LoadSong(s_song, 16 + s_count * 8);
    }

    // Sums the wait of the next polls, in hblanks.
    static uint32_t hblanksOver(unsigned polls) {
        uint32_t sum = 0;
        for (unsigned i = 0; i < polls; i++) {
            PSM_Poll();
            sum += PSM_hblanks;
        }
        return sum;
    }

    // Lines per second of the console and the video mode the test runs on.
    static uint32_t hblankRate() {
        int palConsole = *((const char *)0xbfc7ff52) == 'E';
        int pal = (GPU_STATUS & 0x00100000) != 0;
        return pal ? (palConsole ? 15625 : 15769) : (palConsole ? 15607 : 15734);
    }

    static uint32_t distance(uint32_t a, uint32_t b) { return a > b ? a - b : b - a; }

    static void waitSamples() {
        for (unsigned i = 0; i < 64; i++) spuWaitKeys();
    }
)

CESTER_TEST(psmplayer_poll_interval, test_instance,
    // 960 Hz is 16.39 hblanks per tick on an NTSC console, and 20000 Hz is
    // less than one: a thousand polls take a thousand ticks, to one hblank.
    loadBank(0);
    startSong(960 << 16);
    event(0, PSM_LONG_WAIT, 0, 1005);
    event(0, PSM_TEMPO_CHANGE, 0, 20000 << 16);
    event(0, PSM_LONG_WAIT, 0, 5000);
    event(0, PSM_END, 0, 0);
    loadSong();
    uint32_t slow = hblanksOver(1000);
    for (unsigned i = 0; i < 10; i++) PSM_Poll();
    uint32_t fast = hblanksOver(1000);
    uint32_t rate = hblankRate();
    uint32_t slowExpected = rate * 1000 / 960, fastExpected = rate * 1000 / 20000;
    ramsyscall_printf("poll_interval: %u hblanks for %u, %u for %u\n", slow, slowExpected, fast, fastExpected);
    uint32_t slowOff = distance(slow, slowExpected), fastOff = distance(fast, fastExpected);
    cester_assert_uint_le(slowOff, 1);
    cester_assert_uint_le(fastOff, 1);
)

CESTER_TEST(psmplayer_pitch_bend, test_instance,
    // The full bend is 2 semitones: 4096 * 2^(2/12) is 4598 and 4096 *
    // 2^(-2/12) is 3649, and 100 cents of fine tune is a semitone, 4340. One
    // cent is 2.4 there. 50 cents is half of one, 4216.
    static const int16_t cents[5] = {200, -200, 100, 50, -50};
    static const uint32_t expected[5] = {4598, 3649, 4340, 4216, 3979};
    for (unsigned i = 0; i < 5; i++) {
        uint32_t pitch = computePitch(60, 60, 0, cents[i]);
        uint32_t off = distance(pitch, expected[i]);
        ramsyscall_printf("pitch_bend: %d cents, %u for %u\n", cents[i], pitch, expected[i]);
        cester_assert_uint_le(off, 3);
    }
)

CESTER_TEST(psmplayer_pitch_high, test_instance,
    // Four octaves and more above the center, the voice plays as fast as it
    // can, with a fine tune or without.
    uint16_t plain = computePitch(108, 60, 0, 0), sharp = computePitch(108, 60, 1, 0);
    uint16_t flat = computePitch(108, 60, -1, 0), top = computePitch(127, 0, 127, 200);
    // Just above the limit, a bend down still brings it back below: 2 octaves
    // and -1 semitone is 4096 * 2^(23/12), 15464.
    uint32_t bent = computePitch(84, 60, 0, -100);
    ramsyscall_printf("pitch_high: %04x %04x %04x %04x, bent %u\n", plain, sharp, flat, top, bent);
    uint32_t off = distance(bent, 15464);
    cester_assert_uint_eq(0x3fff, plain);
    cester_assert_uint_eq(0x3fff, sharp);
    cester_assert_uint_eq(0x3fff, flat);
    cester_assert_uint_eq(0x3fff, top);
    cester_assert_uint_le(off, 9);
)

CESTER_TEST(psmplayer_song_after_silence, test_instance,
    // PSM_Silence stops the song, not the SPU: a song loaded after it plays,
    // unmuted and with the bank's reverb, SPUCNT bits 14 and 7.
    loadBank(0);
    uint16_t loaded = SPU_CTRL;
    startSong(50 << 16);
    noteOn(0, 0, 60, 0);
    event(100, PSM_END, 0, 0);
    PSM_Silence();
    loadSong();
    PSM_Poll();
    uint16_t ctrl = SPU_CTRL;
    ramsyscall_printf("song_after_silence: SPUCNT %04x, %04x after the bank\n", ctrl, loaded);
    cester_assert_uint_eq(0xc080, loaded);
    cester_assert_uint_eq(0xc080, ctrl);
)

CESTER_TEST(psmplayer_load_song_releases, test_instance,
    // A song loaded over a playing one releases the notes it was holding.
    loadBank(0);
    startSong(50 << 16);
    noteOn(0, 0, 60, 0);
    event(100, PSM_END, 0, 0);
    loadSong();
    PSM_Poll();
    waitSamples();
    int held = SPU_VOICES[0].currentVolume != 0;
    startSong(50 << 16);
    event(100, PSM_END, 0, 0);
    loadSong();
    PSM_Poll();
    waitSamples();
    int after = SPU_VOICES[0].currentVolume != 0;
    ramsyscall_printf("load_song_releases: held %d, after %d\n", held, after);
    cester_assert_int_eq(1, held);
    cester_assert_int_eq(0, after);
)

CESTER_TEST(psmplayer_bank_numbering, test_instance,
    // A standard VAB numbers its samples from 1, with an empty size entry 0:
    // both are uploaded, and tone 1 plays the second one, at 0x1050. A bank
    // numbered from 0 loads the same way.
    static const uint8_t first[2] = {1, 0};
    for (unsigned i = 0; i < 2; i++) {
        loadBank(first[i]);
        uint32_t uploaded = s_uploaded;
        startSong(50 << 16);
        noteOn(0, 0, 60, 1);
        event(100, PSM_END, 0, 0);
        loadSong();
        PSM_Poll();
        uint32_t start = SPU_VOICES[0].sampleStartAddr << 3;
        ramsyscall_printf("bank_numbering: from %u, %u bytes, tone 1 at %04x\n", first[i], uploaded, start);
        cester_assert_uint_eq(128, uploaded);
        cester_assert_uint_eq(0x1050, start);
    }
)

CESTER_TEST(psmplayer_other_voices, test_instance,
    // Voices from PSM_voiceCount up are the program's: a key on or key off it
    // has just written for voice 20 or 21 is still there after a poll that
    // only keys voice 0.
    loadBank(0);
    startSong(50 << 16);
    noteOn(0, 0, 60, 0);
    event(1, PSM_NOTE_OFF, 0, 60);
    event(100, PSM_END, 0, 0);
    loadSong();
    SPU_KEY_ON_HIGH = 0x10;
    PSM_Poll();
    uint16_t on = SPU_KEY_ON_HIGH, song = SPU_KEY_ON_LOW;
    waitSamples();
    SPU_KEY_OFF_HIGH = 0x20;
    PSM_Poll();
    PSM_Poll();
    uint16_t off = SPU_KEY_OFF_HIGH;
    ramsyscall_printf("other_voices: key on %04x %04x, key off %04x\n", on, song, off);
    cester_assert_uint_eq(0x10, on);
    cester_assert_uint_eq(1, song);
    cester_assert_uint_eq(0x20, off);
)

CESTER_TEST(psmplayer_loop_point, test_instance,
    // END goes back to the LOOP_POINT: the note after it plays again on every
    // tenth poll.
    loadBank(0);
    startSong(50 << 16);
    event(0, PSM_LOOP_POINT, 0, 0);
    event(5, PSM_USER, 0, 1);
    event(5, PSM_END, 0, 0);
    loadSong();
    unsigned users = 0;
    struct PSM_Notify n;
    for (unsigned i = 0; i < 100; i++) {
        PSM_Poll();
        while (PSM_PopNotify(&n)) users++;
    }
    ramsyscall_printf("loop_point: %u passes, playing %d\n", users, PSM_playing);
    cester_assert_uint_eq(10, users);
    cester_assert_int_eq(1, PSM_playing);
)

CESTER_TEST(psmplayer_end_without_loop, test_instance,
    // PSM.md: without a loop point, playback stops at END, and nothing past
    // it is played.
    loadBank(0);
    startSong(50 << 16);
    event(0, PSM_USER, 0, 1);
    event(5, PSM_END, 0, 0);
    event(0, PSM_USER, 0, 2);
    loadSong();
    unsigned users = 0;
    struct PSM_Notify n;
    for (unsigned i = 0; i < 100; i++) {
        PSM_Poll();
        while (PSM_PopNotify(&n)) users++;
    }
    ramsyscall_printf("end_without_loop: %u user events, playing %d\n", users, PSM_playing);
    cester_assert_uint_eq(1, users);
    cester_assert_int_eq(0, PSM_playing);
)

CESTER_TEST(psmplayer_empty_loop, test_instance,
    // A loop that lasts no time at all stops the song rather than the program.
    loadBank(0);
    startSong(50 << 16);
    event(0, PSM_LOOP_POINT, 0, 0);
    event(0, PSM_END, 0, 0);
    loadSong();
    PSM_Poll();
    ramsyscall_printf("empty_loop: playing %d\n", PSM_playing);
    cester_assert_int_eq(0, PSM_playing);
)
