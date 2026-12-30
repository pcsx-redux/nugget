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
#ifndef ITPLAYER_STATE_PLAYER
#define ITPLAYER_STATE_PLAYER
#include "common/syscalls/syscalls.h"
#include "players/itplayer/itplayer.c"
#endif

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
    // A 4 channels song with one pattern of 16 rows at speed 1, so each poll plays one row, built in
    // memory. Instruments 1 to 4 have New Note Actions 0 to 3 and play sample 1. sampleBytes is 0 and
    // IT_Load gets no samples, so nothing is uploaded: the voices play whatever SPU RAM holds, and the
    // tests only read back the player state and registers.
    enum {
        HEADER = 216, ORDERS = HEADER, PATTERNS = ORDERS + 4, INSTRUMENTS = PATTERNS + 8,
        SAMPLES = INSTRUMENTS + 4 * 500, MACROS = SAMPLES + 2 * 48, DATA = MACROS + 288 + 64,
        ROWS = 16, CHANNELS = 4, C5 = 60, KEY_OFF = 255, CUT = 254,
    };
    static uint8_t s_file[4096] __attribute__((aligned(4)));
    struct Cell { int note; uint8_t ins, fx, param, volume; };  // no volume column if 0
    static struct Cell s_cells[ROWS][CHANNELS];

    static struct ITSongHeader *header() { return (struct ITSongHeader *)s_file; }
    static struct ITInstrument *instrument(unsigned i) { return (struct ITInstrument *)(s_file + INSTRUMENTS) + i - 1; }
    static struct ITSample *sample(unsigned i) { return (struct ITSample *)(s_file + SAMPLES) + i - 1; }

    static void buildSong() {
        __builtin_memset(s_file, 0, sizeof(s_file));
        for (unsigned r = 0; r < ROWS; r++) for (unsigned c = 0; c < CHANNELS; c++) s_cells[r][c] = (struct Cell){-1, 0, 0, 0, 0};
        struct ITSongHeader *h = header();
        h->magic[0] = 'P'; h->magic[1] = 'S'; h->magic[2] = 'I'; h->magic[3] = 'T';
        h->version = 1;
        h->headerSize = HEADER;
        h->channels = CHANNELS;
        h->flags = 1;
        h->speed = 1;
        h->tempo = 125;
        h->globalVolume = 128;
        h->mixVolume = 48;
        h->separation = 128;
        h->songLength = 1;
        h->numPatterns = 1;
        h->numInstruments = 4;
        h->numSamples = 2;
        h->ordersOffset = ORDERS;
        h->patternsOffset = PATTERNS;
        h->instrumentsOffset = INSTRUMENTS;
        h->samplesOffset = SAMPLES;
        for (unsigned c = 0; c < 64; c++) h->channelPan[c] = 32, h->channelVolume[c] = 64;
        for (unsigned i = 1; i <= 4; i++) {
            struct ITInstrument *ins = instrument(i);
            ins->nna = i - 1;
            ins->globalVolume = 128;
            ins->fadeout = 512;
            ins->defaultPan = 128;
            for (unsigned n = 0; n < 120; n++) ins->keymap[n][0] = n, ins->keymap[n][1] = 1;
        }
        for (unsigned i = 1; i <= 2; i++) {
            struct ITSample *s = sample(i);
            s->spuLength = 64;
            s->length = 56;
            s->loopStart = 0;
            s->loopLength = 56;
            s->headSamples = 56;
            s->c5speed = 44100;
            s->scale = 65536;
            s->flags = 1;
            s->globalVolume = 64;
            s->volume = 64;
        }
    }

    static void setCell(unsigned row, unsigned channel, int note, unsigned ins, char fx, unsigned param) {
        s_cells[row][channel] = (struct Cell){note, ins, fx ? fx - 'A' + 1 : 0, param, s_cells[row][channel].volume};
    }

    static unsigned load(unsigned voices) {
        uint8_t *p = s_file + DATA;
        for (unsigned r = 0; r < ROWS; r++) {
            for (unsigned c = 0; c < CHANNELS; c++) {
                const struct Cell *cell = &s_cells[r][c];
                unsigned mask = (cell->note >= 0 ? 1 : 0) | (cell->ins ? 2 : 0) | (cell->volume ? 4 : 0) | (cell->fx ? 8 : 0);
                if (!mask) continue;
                *p++ = 0x81 + c;
                *p++ = mask;
                if (mask & 1) *p++ = cell->note;
                if (mask & 2) *p++ = cell->ins;
                if (mask & 4) *p++ = cell->volume;
                if (mask & 8) *p++ = cell->fx, *p++ = cell->param;
            }
            *p++ = 0;
        }
        struct ITPatternEntry *pat = (struct ITPatternEntry *)(s_file + PATTERNS);
        pat->offset = DATA;
        pat->rows = ROWS;
        return IT_Load(s_file, NULL, voices);
    }

    static void poll(unsigned count) { while (count--) IT_Poll(); }

    static unsigned activeVoices() {
        unsigned n = 0;
        for (unsigned i = 0; i < 24; i++) n += s_voices[i].active;
        return n;
    }

    // The tests that listen to the SPU itself, with silent samples: a voice
    // that was keyed on has an ADSR volume.
    static void silenceVoices() {
        for (unsigned i = 0; i < 4; i++) spuWaitKeys();
        SPU_KEY_OFF_LOW = 0xffff;
        SPU_KEY_OFF_HIGH = 0xffff;
        for (unsigned i = 0; i < 64; i++) spuWaitKeys();
    }

    static uint32_t playingVoices() {
        for (unsigned i = 0; i < 8; i++) spuWaitKeys();
        uint32_t playing = 0;
        for (unsigned v = 0; v < 24; v++) if (SPU_VOICES[v].currentVolume != 0) playing |= 1 << v;
        return playing;
    }

    // Puts one macro in the table, at slot 0 to 143.
    static void setMacro(unsigned slot, const uint8_t *commands, unsigned size) {
        header()->macrosOffset = MACROS;
        struct ITMacros *m = (struct ITMacros *)(s_file + MACROS);
        unsigned at = 288;
        for (unsigned i = 0; i < 144; i++) if (m->offsets[i]) at += 16;
        m->offsets[slot] = at;
        __builtin_memcpy(s_file + MACROS + at, commands, size);
    }

    static unsigned pitchOf(unsigned channel) { return SPU_VOICES[s_channels[channel].voice].sampleRate; }
)

CESTER_TEST(refuses_other_files, itplayer_tests,
    buildSong();
    cester_assert_uint_eq(CHANNELS, IT_Check(s_file));
    header()->magic[3] = 'M';
    cester_assert_uint_eq(0, IT_Check(s_file));
    cester_assert_uint_eq(0, load(24));
    poll(2);
    buildSong();
    header()->version = 2;
    cester_assert_uint_eq(0, load(24));
    // an order past the patterns, and no order to play at all
    buildSong();
    s_file[ORDERS] = 1;
    cester_assert_uint_eq(0, load(24));
    s_file[ORDERS] = 254;
    cester_assert_uint_eq(0, load(24));
)

CESTER_TEST(a_stolen_voice_forgets_the_effects_of_the_old_note, itplayer_tests,
    buildSong();
    setCell(0, 0, C5, 1, 0, 0);
    setCell(1, 0, -1, 0, 'H', 0);
    setCell(1, 1, C5 + 12, 1, 0, 0);
    load(1);
    poll(2);
    cester_assert_uint_eq(0x2000, pitchOf(1));
)

CESTER_TEST(new_note_actions, itplayer_tests,
    // cut keeps one voice; continue, off and fade each leave the old note its own
    static const unsigned voices[4] = {1, 2, 2, 2};
    for (unsigned ins = 1; ins <= 4; ins++) {
        buildSong();
        setCell(0, 0, C5, ins, 0, 0);
        setCell(1, 0, C5 + 4, ins, 0, 0);
        cester_assert_uint_eq(CHANNELS, load(24));
        poll(1);
        cester_assert_uint_eq(1, activeVoices());
        poll(1);
        cester_assert_uint_eq(voices[ins - 1], activeVoices());
        poll(1);
        // a fadeout of 512 is over on its second tick; without an envelope, a key off fades too
        cester_assert_uint_eq(ins == 2 ? 2 : 1, activeVoices());
    }
)

CESTER_TEST(duplicate_check_cuts_the_same_note, itplayer_tests,
    buildSong();
    instrument(2)->dct = 1;
    setCell(0, 0, C5, 2, 0, 0);
    setCell(1, 0, C5 + 4, 2, 0, 0);
    setCell(2, 0, C5, 2, 0, 0);
    load(24);
    poll(3);
    cester_assert_uint_eq(2, activeVoices());
)

CESTER_TEST(steals_the_quietest_background_note, itplayer_tests,
    buildSong();
    setCell(0, 0, C5, 2, 0, 0);
    setCell(0, 1, C5 + 1, 2, 0, 0);
    setCell(1, 0, C5 + 2, 2, 'M', 0x20);
    setCell(2, 0, C5 + 3, 2, 'M', 0x40);
    setCell(3, 1, C5 + 4, 2, 0, 0);
    // three voices: at row 2 both of channel 1's notes and channel 2's hold them; the first is full volume
    // and the second half, so the second goes
    load(3);
    poll(3);
    cester_assert_uint_eq(3, activeVoices());
    unsigned found = 0;
    for (unsigned i = 0; i < 3; i++) found |= 1u << (s_voices[i].note - C5);
    cester_assert_uint_eq(1 | 2 | 8, found);
    // at row 3 only the oldest is in the background
    poll(1);
    found = 0;
    for (unsigned i = 0; i < 3; i++) found |= 1u << (s_voices[i].note - C5);
    cester_assert_uint_eq(8 | 16, found & ~2u);
    for (unsigned i = 3; i < 24; i++) cester_assert_uint_eq(0, s_voices[i].active);
)

CESTER_TEST(notes_of_one_tick_do_not_steal_each_other, itplayer_tests,
    buildSong();
    for (unsigned c = 0; c < 3; c++) setCell(0, c, C5 + c, 1, 0, 0);
    load(2);
    poll(1);
    cester_assert_uint_eq(C5, s_voices[0].note);
    cester_assert_uint_eq(C5 + 1, s_voices[1].note);
    cester_assert_uint_eq(NO_VOICE, s_channels[2].voice);
)

CESTER_TEST(pitch_of_notes_and_slides, itplayer_tests,
    // 44100 Hz at C-5 is 0x1000
    buildSong();
    setCell(0, 0, C5, 1, 0, 0);
    setCell(1, 0, C5 + 12, 1, 0, 0);
    setCell(2, 0, C5 - 12, 1, 0, 0);
    setCell(3, 0, C5, 1, 'E', 0xf4);  // four fine steps of 1/16 semitone: a quarter tone down
    load(24);
    poll(1);
    cester_assert_uint_eq(0x1000, pitchOf(0));
    poll(1);
    cester_assert_uint_eq(0x2000, pitchOf(0));
    poll(1);
    cester_assert_uint_eq(0x0800, pitchOf(0));
    poll(1);
    cester_assert_uint_eq(4037, pitchOf(0));
)

CESTER_TEST(pitch_with_amiga_slides, itplayer_tests,
    buildSong();
    header()->flags = 0;
    sample(1)->c5speed = 8363;
    setCell(0, 0, C5, 1, 0, 0);
    setCell(1, 0, -1, 0, 'E', 0xf8);  // period 1712 to 1744
    load(24);
    poll(1);
    cester_assert_uint_eq(777, pitchOf(0));
    poll(1);
    cester_assert_uint_eq(763, pitchOf(0));
)

CESTER_TEST(sustain_loop_exit, itplayer_tests,
    buildSong();
    sample(1)->flags = 4;
    sample(1)->tailOffset = 32;
    sample(1)->length = 84;
    setCell(0, 0, C5, 1, 0, 0);
    setCell(1, 0, KEY_OFF, 0, 0, 0);
    load(24);
    poll(1);
    cester_assert_uint_eq(0, s_voices[0].tail);
    poll(1);
    cester_assert_uint_eq(2, s_voices[0].tail);
    cester_assert_uint_eq((0x1010 + 32) >> 3, SPU_VOICES[0].sampleRepeatAddr);
)

CESTER_TEST(long_notes_keep_their_position, itplayer_tests,
    buildSong();
    header()->tempo = 255;
    sample(1)->flags = 4;
    sample(1)->length = sample(1)->loopLength = sample(1)->headSamples = 5600;
    setCell(0, 0, C5, 1, 0, 0);
    // around the rows after the note, for as long as it takes
    setCell(15, 1, -1, 0, 'C', 1);
    load(24);
    poll(985);
    cester_assert_uint_eq(985 * 110250 / 255 % 5600, s_voices[0].position >> 12);
)

CESTER_TEST(a_loop_start_outlives_its_pattern, itplayer_tests,
    buildSong();
    header()->songLength = 2;
    setCell(1, 0, -1, 0, 'S', 0xb1);
    setCell(5, 0, -1, 0, 'S', 0xb0);
    setCell(6, 0, -1, 0, 'C', 1);
    load(24);
    // rows 0, 1, 0 and 1 to 6, then row 1 of the next order goes to row 5
    poll(9);
    cester_assert_uint_eq(1, IT_CurrentOrder);
    cester_assert_uint_eq(1, IT_CurrentRow);
    poll(1);
    cester_assert_uint_eq(1, IT_CurrentOrder);
    cester_assert_uint_eq(5, IT_CurrentRow);
)

CESTER_TEST(a_jump_wins_over_a_loop_on_its_left, itplayer_tests,
    buildSong();
    setCell(1, 0, -1, 0, 'S', 0xb0);
    setCell(2, 0, -1, 0, 'S', 0xb1);
    setCell(2, 1, -1, 0, 'B', 0);
    load(24);
    poll(3);
    cester_assert_uint_eq(0, IT_CurrentRow);
)

CESTER_TEST(pattern_delays, itplayer_tests,
    // the leftmost one counts
    buildSong();
    setCell(0, 0, -1, 0, 'S', 0xe0);
    setCell(0, 1, -1, 0, 'S', 0xe1);
    load(24);
    poll(1);
    cester_assert_uint_eq(1, IT_CurrentRow);
    // each time around plays a delayed note again, but only the first one does a fine slide
    buildSong();
    header()->speed = 3;
    s_cells[0][0].volume = 75 + 4;
    setCell(0, 0, C5, 1, 0, 0);
    setCell(0, 1, C5, 1, 'S', 0xd1);
    setCell(0, 2, -1, 0, 'S', 0xe1);
    load(24);
    poll(2);
    cester_assert_uint_eq(2, s_keyOn);
    poll(3);
    cester_assert_uint_eq(0, IT_CurrentRow);
    cester_assert_uint_eq(2, s_keyOn);
    cester_assert_uint_eq(60, s_channels[0].volume);
)

CESTER_TEST(a_note_without_a_sample_is_not_played, itplayer_tests,
    // and nothing in its cell is, if the instrument is there too
    for (unsigned ins = 0; ins < 2; ins++) {
        buildSong();
        instrument(1)->keymap[C5 + 2][1] = 0;
        setCell(0, 0, C5, 1, 0, 0);
        setCell(1, 0, C5 + 2, ins, 'A', 5);
        load(24);
        poll(2);
        cester_assert_uint_eq(1, activeVoices());
        cester_assert_uint_eq(0x1000, pitchOf(0));
        cester_assert_uint_eq(ins ? 1 : 5, IT_Speed);
    }
)

CESTER_TEST(tone_portamento_to_another_sample, itplayer_tests,
    // plain Gxx starts it at the rate of the old one, compatible Gxx keeps the old one
    for (unsigned compatible = 0; compatible < 2; compatible++) {
        buildSong();
        if (compatible) header()->flags |= 4;
        instrument(1)->keymap[C5 + 2][1] = 2;
        sample(2)->c5speed = 22050;
        setCell(0, 0, C5, 1, 0, 0);
        setCell(1, 0, C5 + 2, 1, 'G', 1);
        load(24);
        poll(2);
        cester_assert_uint_eq(compatible ? 1 : 2, s_voices[0].sample - s_samples + 1);
        cester_assert_uint_eq(0x1000, pitchOf(0));
    }
)

CESTER_TEST(another_instrument_alone_starts_the_note_again, itplayer_tests,
    buildSong();
    setCell(0, 0, C5, 1, 0, 0);
    setCell(1, 0, -1, 1, 0, 0);
    setCell(2, 0, -1, 2, 0, 0);
    load(24);
    poll(2);
    cester_assert_uint_eq(0, s_keyOn);
    poll(1);
    cester_assert_uint_eq(1, s_keyOn);
)

CESTER_TEST(a_paused_envelope_holds_its_value, itplayer_tests,
    buildSong();
    instrument(1)->vol.flags = 1;
    instrument(1)->vol.count = 2;
    instrument(1)->vol.values[0] = 64;
    instrument(1)->vol.ticks[1] = 1;
    setCell(0, 0, C5, 1, 0, 0);
    setCell(1, 0, -1, 0, 'S', 0x77);
    setCell(4, 0, -1, 0, 'S', 0x78);
    load(24);
    poll(4);
    cester_assert_uint_eq(1, activeVoices());
    poll(1);
    cester_assert_uint_eq(0, activeVoices());
)

CESTER_TEST(an_instrument_alone_restarts_a_note_its_envelope_ended, itplayer_tests,
    // but not one the pattern cut
    for (unsigned cut = 0; cut < 2; cut++) {
        buildSong();
        instrument(1)->vol.flags = cut ? 0 : 1;
        instrument(1)->vol.count = 2;
        instrument(1)->vol.values[0] = 64;
        instrument(1)->vol.ticks[1] = 1;
        setCell(0, 0, C5, 1, 0, 0);
        if (cut) setCell(2, 0, CUT, 0, 0, 0);
        setCell(4, 0, -1, 1, 0, 0);
        load(24);
        poll(4);
        cester_assert_uint_eq(0, activeVoices());
        poll(1);
        cester_assert_uint_eq(cut ? 0 : 1, activeVoices());
    }
)

CESTER_TEST(an_envelope_without_nodes_does_nothing, itplayer_tests,
    // tone portamento from an instrument with a volume envelope to one without
    buildSong();
    instrument(1)->vol.flags = 1;
    instrument(1)->vol.count = 1;
    instrument(1)->vol.values[0] = 64;
    setCell(0, 0, C5, 1, 0, 0);
    setCell(1, 0, C5, 2, 'G', 1);
    load(24);
    poll(1);
    const unsigned level = s_voices[0].level;
    cester_assert_uint_ne(0, level);
    poll(1);
    cester_assert_uint_eq(level, s_voices[0].level);
)

CESTER_TEST(an_envelope_can_use_every_tick, itplayer_tests,
    buildSong();
    instrument(1)->fadeout = 0;
    instrument(1)->vol.flags = 1;
    instrument(1)->vol.count = 2;
    instrument(1)->vol.values[0] = 64;
    instrument(1)->vol.values[1] = 32;
    for (unsigned last = 65534; last < 65536; last++) {
        instrument(1)->vol.ticks[1] = last;
        setCell(0, 0, C5, 1, 0, 0);
        load(24);
        poll(1);
        const unsigned level = s_voices[0].level;
        s_voices[0].envTick[0] = 65533;
        poll(5);
        cester_assert_uint_eq(level / 2, s_voices[0].level);
    }
)

CESTER_TEST(retrigger_counts_from_a_key_off, itplayer_tests,
    // every third tick, from the row of the key off on
    buildSong();
    instrument(1)->fadeout = 8;
    setCell(0, 0, C5, 1, 'Q', 3);
    setCell(1, 0, -1, 0, 'Q', 3);
    setCell(2, 0, KEY_OFF, 0, 'Q', 3);
    for (unsigned r = 3; r < 6; r++) setCell(r, 0, -1, 0, 'Q', 3);
    load(24);
    uint32_t retriggered = 0;
    for (unsigned r = 0; r < 6; r++) {
        poll(1);
        if (s_keyOn) retriggered |= 1 << r;
    }
    cester_assert_uint_eq(0x21, retriggered);
)

CESTER_TEST(volume_column_vibrato_comes_after_the_slide, itplayer_tests,
    unsigned pitch[2];
    for (unsigned slide = 0; slide < 2; slide++) {
        buildSong();
        setCell(0, 0, C5, 1, 'H', 0x41);
        s_cells[1][0].volume = 204;
        if (slide) setCell(1, 0, -1, 0, 'F', 0xff);
        load(24);
        poll(2);
        pitch[slide] = pitchOf(0);
    }
    cester_assert_true(pitch[1] > pitch[0]);
)

CESTER_TEST(macros_drive_the_spu, itplayer_tests,
    buildSong();
    static const uint8_t noise[] = {1, 0x2a, 3, 1, 0};
    static const uint8_t off[] = {1, 0x40, 3, 0, 0};
    static const uint8_t attack[] = {5, 1, 0x86, 9, 0x20, 10, 7, 11, 9, 0};
    setMacro(16, noise, sizeof(noise));
    setMacro(17, off, sizeof(off));
    static const uint8_t slower[] = {1, 0x15, 0};
    setMacro(18, slower, sizeof(slower));
    setCell(5, 0, C5, 1, 'Z', 0x82);
    setMacro(2, attack, sizeof(attack));
    setCell(0, 0, C5, 1, 'Z', 0x80);
    setCell(1, 0, -1, 0, 'Z', 0x81);
    setCell(2, 1, -1, 0, 'S', 0xf2);
    setCell(3, 1, C5, 1, 'Z', 0x35);
    setCell(4, 1, C5, 1, 'Z', 0x12);
    load(24);
    poll(1);
    unsigned v = s_channels[0].voice;
    cester_assert_uint_eq(1u << v, s_noiseMask);
    cester_assert_uint_eq(1u << v, s_reverbMask);
    cester_assert_uint_eq(0xc000 | (0x2a << 8), SPU_CTRL);
    poll(1);
    cester_assert_uint_eq(0, s_noiseMask);
    cester_assert_uint_eq(0, s_reverbMask);
    poll(2);
    v = s_channels[1].voice;
    cester_assert_uint_eq(0x8000 | (0x35 << 8) | 0x0f, SPU_VOICES[v].adsrLo);
    cester_assert_uint_eq(0x4000 | (0x20 << 6) | 0x20 | 7, SPU_VOICES[v].adsrHi);
    poll(1);
    cester_assert_uint_eq(0x8000 | (0x12 << 8) | 0x0f, SPU_VOICES[s_channels[1].voice].adsrLo);
    poll(1);
    cester_assert_uint_eq(0xc000 | (0x15 << 8), SPU_CTRL);
)

CESTER_TEST(modulated_channels_own_neighbouring_voices, itplayer_tests,
    buildSong();
    static const uint8_t pmod[] = {2, 1, 0};
    setMacro(16, pmod, sizeof(pmod));
    header()->pmodChannels[0] = 1u << 2;
    setCell(0, 0, C5, 2, 0, 0);
    setCell(0, 1, C5, 2, 0, 0);
    setCell(0, 2, C5, 2, 'Z', 0x80);
    setCell(1, 1, C5 + 2, 2, 0, 0);
    load(24);
    poll(2);
    cester_assert_uint_eq(0, s_channels[1].voice);
    cester_assert_uint_eq(1, s_channels[2].voice);
    cester_assert_uint_eq(1u << 1, s_pmodMask);
    cester_assert_uint_eq(3, activeVoices());
    // no room for the two of them
    cester_assert_uint_eq(0, load(1));
)

CESTER_TEST(sound_effects_stay_off_the_song, itplayer_tests,
    buildSong();
    load(20);
    SPU_VOICES[19].sampleRate = 0x123;
    IT_PlaySoundEffect(19, 1, C5, 64);
    cester_assert_uint_eq(0x123, SPU_VOICES[19].sampleRate);
    IT_PlaySoundEffect(20, 1, C5, 64);
    cester_assert_uint_eq(0x1000, SPU_VOICES[20].sampleRate);
    poll(ROWS + 1);
    cester_assert_uint_eq(0x1000, SPU_VOICES[20].sampleRate);
    IT_Silence();
)

CESTER_TEST(itplayer_sound_effects_in_a_row, test_instance,
    // Sound effects right before and after a poll that keys two of the song's
    // voices on: all of them play, the song's and the effects'.
    static uint8_t silence[64] __attribute__((aligned(4)));
    for (unsigned i = 0; i < 4; i++) silence[i * 16 + 1] = i == 0 ? 4 : i == 3 ? 3 : 2;
    buildSong();
    for (unsigned r = 0; r < ROWS; r++) for (unsigned c = 0; c < 2; c++) setCell(r, c, C5, 1, 0, 0);
    load(10);
    spuUploadRAM(SPU_BASE, silence, sizeof(silence));
    unsigned lost = 0;
    for (unsigned run = 0; run < 16; run++) {
        silenceVoices();
        cester_assert_uint_eq(0, playingVoices());
        IT_PlaySoundEffect(10, 1, C5, 32);
        IT_Poll();
        uint32_t song = s_keyOn;
        IT_PlaySoundEffect(11, 1, C5, 32);
        IT_PlaySoundEffect(12, 1, C5, 32);
        IT_PlaySoundEffect(20, 1, C5, 32);
        IT_PlaySoundEffect(21, 1, C5, 32);
        uint32_t playing = playingVoices();
        cester_assert_uint_ne(0, song & (song - 1));
        if (playing != (0x301c00 | song)) lost++;
        if (playing != (0x301c00 | song)) ramsyscall_printf("sound_effects_in_a_row: run %u, voices %x, song's %x\n", run, playing, song);
    }
    cester_assert_uint_eq(0, lost);
    IT_Silence();
)

// clang-format on
