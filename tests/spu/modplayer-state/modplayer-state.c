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
#ifndef MODPLAYER_STATE_PLAYER
#define MODPLAYER_STATE_PLAYER
#include "common/hardware/spuinit.h"
#include "common/syscalls/syscalls.h"
// Called from inside the player's key waits, where a timer interrupt can land.
static void (*s_waitHook)(void) = NULL;
static void waitKeysHooked(void) {
    void (*hook)(void) = s_waitHook;
    s_waitHook = NULL;
    if (hook) hook();
    spuWaitKeys();
}
#define spuWaitKeys waitKeysHooked
#include "modplayer/modplayer.c"
#undef spuWaitKeys
#endif

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
    // A .hit module with one pattern and 4 channels, or up to 8, built in
    // memory. Samples are one silent looped block each; the tests only read
    // back the player state.
    static uint8_t s_module[sizeof(struct MODFileFormat) + 8 * 0x100 + 16] __attribute__((aligned(4)));
    static unsigned s_width = 4;

    static uint8_t *cell(unsigned row, unsigned channel) {
        return s_module + sizeof(struct MODFileFormat) + (row * s_width + channel) * 4;
    }

    static void setCell(unsigned row, unsigned channel, unsigned sample, unsigned period, unsigned fx, unsigned param) {
        uint8_t *c = cell(row, channel);
        c[0] = (sample & 0xf0) | (period >> 8);
        c[1] = period & 0xff;
        c[2] = ((sample & 0x0f) << 4) | fx;
        c[3] = param;
    }

    static void buildModuleWith(unsigned channels, unsigned orders) {
        s_width = channels;
        __builtin_memset(s_module, 0, sizeof(s_module));
        struct MODFileFormat *m = (struct MODFileFormat *)s_module;
        for (unsigned i = 0; i < 2; i++) {
            m->samples[i].lenarr[1] = 16;
            m->samples[i].volume = 64;
            m->samples[i].repeatLength = 1;
        }
        m->songLength = orders;
        m->signature[0] = 'H';
        m->signature[1] = 'I';
        m->signature[2] = 'T';
        m->signature[3] = '0' + channels;
    }

    static void buildModule() { buildModuleWith(4, 1); }

    static void loadModule() {
        MOD_LoadEx((const struct MODFileFormat *)s_module, (const uint8_t *)-1);
    }

    // Loads the module and records voice 0's sample rate after each poll.
    static void ratesFromStart(const char *name, uint16_t *rates, unsigned polls) {
        loadModule();
        ramsyscall_printf("%s:", name);
        for (unsigned i = 0; i < polls; i++) {
            MOD_Poll();
            rates[i] = SPU_VOICES[0].sampleRate;
            ramsyscall_printf(" %u", rates[i]);
        }
        ramsyscall_printf("\n");
    }

    // Loads the module and records which row each of the first rows played is,
    // from the row pointer, as MOD_CurrentRow is already the next one's.
    static void rowsFromStart(const char *name, uint8_t *rows, unsigned count) {
        loadModule();
        ramsyscall_printf("%s:", name);
        for (unsigned i = 0; i < count; i++) {
            MOD_Poll();
            rows[i] = (MOD_RowPointer - cell(0, 0)) / (s_width * 4);
            ramsyscall_printf(" %u", rows[i]);
            for (unsigned t = 0; t < 5; t++) MOD_Poll();
        }
        ramsyscall_printf("\n");
    }

    static void pollHook(void) { MOD_Poll(); }

    // Runs the player until it has processed the given row: the first poll
    // plays row 0, then each row takes 6 more at the default speed.
    static void playThroughRow(unsigned row) {
        MOD_LoadEx((const struct MODFileFormat *)s_module, (const uint8_t *)-1);
        for (unsigned i = 0; i < row * 6 + 1; i++) MOD_Poll();
    }

    // Plays row 0, then records channel 0's key-on count after each of the
    // next polls, starting with row 1's tick 0, and prints them.
    static void keyOnsAfterRow0(const char *name, uint8_t *keyOns, unsigned polls) {
        MOD_LoadEx((const struct MODFileFormat *)s_module, (const uint8_t *)-1);
        for (unsigned i = 0; i < 6; i++) MOD_Poll();
        ramsyscall_printf("%s: row 0 key-ons %u, then per poll:", name, s_channelData[0].keyOns);
        for (unsigned i = 0; i < polls; i++) {
            MOD_Poll();
            keyOns[i] = s_channelData[0].keyOns;
            ramsyscall_printf(" %u", keyOns[i]);
        }
        ramsyscall_printf("\n");
    }

    // Keys every voice off and waits for all of them to be silent. A voice
    // doesn't see a key-off within four samples of its key-on.
    static void silenceVoices() {
        for (unsigned i = 0; i < 4; i++) spuWaitKeys();
        SPU_KEY_OFF_LOW = 0xffff;
        SPU_KEY_OFF_HIGH = 0xffff;
        for (unsigned i = 0; i < 64; i++) spuWaitKeys();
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

CESTER_TEST(modplayer_lookup_b3, test_instance,
    // B-3, the last note of the table, period 113.
    buildModule();
    setCell(0, 0, 1, 113, 0, 0);
    playThroughRow(0);
    cester_assert_uint_eq(35, s_channelData[0].note);
    cester_assert_int_eq(113, s_channelData[0].period);
)

CESTER_TEST(modplayer_lookup_c1, test_instance,
    // C-1, the first note of the table, period 856.
    buildModule();
    setCell(0, 0, 1, 856, 0, 0);
    playThroughRow(0);
    cester_assert_uint_eq(0, s_channelData[0].note);
    cester_assert_int_eq(856, s_channelData[0].period);
)

CESTER_TEST(modplayer_cd_audio_off, test_instance,
    // Without psyqo, loading a song and silencing it turn CD audio off.
    buildModule();
    SPU_VOL_CD_LEFT = SPU_VOL_CD_RIGHT = 0x7fff;
    SPU_CTRL = 0xc001;
    loadModule();
    uint16_t ctrl = SPU_CTRL, left = SPU_VOL_CD_LEFT, right = SPU_VOL_CD_RIGHT;
    SPU_CTRL = 0xc001;
    MOD_Silence();
    uint16_t silenced = SPU_CTRL;
    ramsyscall_printf("cd_audio_off: SPUCNT %04x CD %04x %04x, silenced %04x\n", ctrl, left, right, silenced);
    cester_assert_uint_eq(0xc000, ctrl);
    cester_assert_uint_eq(0, left);
    cester_assert_uint_eq(0, right);
    cester_assert_uint_eq(0x8000, silenced);
)

CESTER_TEST(modplayer_e5x_current_sample, test_instance,
    // E5x on a row without a sample number sets the finetune of the
    // channel's current sample, here sample 2, and not sample 1's.
    buildModule();
    setCell(0, 0, 2, 428, 0, 0);
    setCell(1, 0, 0, 0, 0xe, 0x53);
    playThroughRow(1);
    cester_assert_uint_eq(3, s_spuInstrumentData[1].finetune);
    cester_assert_uint_eq(0, s_spuInstrumentData[0].finetune);
)

CESTER_TEST(modplayer_e5x_row_sample, test_instance,
    // E5x on a row with a sample number sets that sample's finetune.
    buildModule();
    setCell(0, 0, 2, 428, 0xe, 0x5d);
    playThroughRow(0);
    cester_assert_uint_eq(13, s_spuInstrumentData[1].finetune);
    cester_assert_uint_eq(0, s_spuInstrumentData[0].finetune);
)

CESTER_TEST(modplayer_e9x_noteless, test_instance,
    // E93 on a row without a note retriggers on tick 0, then on tick 3, like
    // pt2-clone's retrigNote, which only skips tick 0 when the row has a note.
    // Row 2 is empty, so its tick 0 keys nothing on.
    uint8_t keyOns[7];
    buildModule();
    setCell(0, 0, 1, 428, 0, 0);
    setCell(1, 0, 0, 0, 0xe, 0x93);
    keyOnsAfterRow0("e9x_noteless", keyOns, 7);
    cester_assert_uint_eq(2, keyOns[0]);
    cester_assert_uint_eq(2, keyOns[1]);
    cester_assert_uint_eq(2, keyOns[2]);
    cester_assert_uint_eq(3, keyOns[3]);
    cester_assert_uint_eq(3, keyOns[4]);
    cester_assert_uint_eq(3, keyOns[5]);
    cester_assert_uint_eq(3, keyOns[6]);
)

CESTER_TEST(modplayer_e9x_with_note, test_instance,
    // E93 on a row with a note: the note keys on at tick 0 and the retrigger
    // does not add a second one there; it retriggers again on tick 3.
    uint8_t keyOns[7];
    buildModule();
    setCell(0, 0, 1, 428, 0, 0);
    setCell(1, 0, 0, 428, 0xe, 0x93);
    keyOnsAfterRow0("e9x_with_note", keyOns, 7);
    cester_assert_uint_eq(2, keyOns[0]);
    cester_assert_uint_eq(2, keyOns[1]);
    cester_assert_uint_eq(2, keyOns[2]);
    cester_assert_uint_eq(3, keyOns[3]);
    cester_assert_uint_eq(3, keyOns[4]);
    cester_assert_uint_eq(3, keyOns[5]);
    cester_assert_uint_eq(3, keyOns[6]);
)

CESTER_TEST(modplayer_e9x_with_note_pattern_delay, test_instance,
    // E93 on a row with a note, and EE1 on channel 1: the row plays twice.
    // pt2-clone runs the effects on tick 0 of the repeat, but its retrigNote
    // still skips tick 0 because the row has a note, so each pass retriggers
    // on tick 3 only. Row 2 is empty, so its tick 0 keys nothing on.
    static const uint8_t expected[13] = {2, 2, 2, 3, 3, 3, 3, 3, 3, 4, 4, 4, 4};
    uint8_t keyOns[13];
    buildModule();
    setCell(0, 0, 1, 428, 0, 0);
    setCell(1, 0, 0, 428, 0xe, 0x93);
    setCell(1, 1, 0, 0, 0xe, 0xe1);
    keyOnsAfterRow0("e9x_with_note_pattern_delay", keyOns, 13);
    for (unsigned i = 0; i < 13; i++) cester_assert_uint_eq(expected[i], keyOns[i]);
)

CESTER_TEST(modplayer_e9x_noteless_pattern_delay, test_instance,
    // E93 on a row without a note, and EE1 on channel 1: with no note to
    // skip for, pt2-clone's retrigNote fires on tick 0 of both passes, and
    // on tick 3 of both.
    static const uint8_t expected[13] = {2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 5, 5, 5};
    uint8_t keyOns[13];
    buildModule();
    setCell(0, 0, 1, 428, 0, 0);
    setCell(1, 0, 0, 0, 0xe, 0x93);
    setCell(1, 1, 0, 0, 0xe, 0xe1);
    keyOnsAfterRow0("e9x_noteless_pattern_delay", keyOns, 13);
    for (unsigned i = 0; i < 13; i++) cester_assert_uint_eq(expected[i], keyOns[i]);
)

CESTER_TEST(modplayer_e9x_every_channel, test_instance,
    // E93 on all four channels of a row retriggers all of them on tick 3, and
    // the SPU has to see all four key-ons. The voices are silenced first, so
    // one that is lost stays silent.
    unsigned lost = 0;
    for (unsigned run = 0; run < 16; run++) {
        buildModule();
        for (unsigned c = 0; c < 4; c++) {
            setCell(0, c, 1, 428, 0, 0);
            setCell(1, c, 0, 0, 0xe, 0x93);
        }
        playThroughRow(1);
        MOD_Poll();
        MOD_Poll();
        silenceVoices();
        uint32_t before = playingVoices();
        cester_assert_uint_eq(0, before);
        MOD_Poll();
        uint32_t playing = playingVoices();
        if (playing != 15) lost++;
        if (playing != 15) ramsyscall_printf("e9x_every_channel: run %u, voices %x\n", run, playing);
    }
    cester_assert_uint_eq(0, lost);
)

CESTER_TEST(modplayer_offset_into_loop, test_instance,
    // 901 starts a sample past the block that sets its repeat address: the
    // player has to write the address, or the voice keeps the last sample's.
    // The loop starts on the second of 4 blocks, and byte 256 wraps to byte
    // 88, in the last one. The blocks are silent and have no flags.
    static uint8_t blocks[64] __attribute__((aligned(4)));
    buildModule();
    struct MODFileFormat *m = (struct MODFileFormat *)s_module;
    m->samples[0].lenarr[1] = 64;
    ((uint8_t *)&m->samples[0].repeatLocation)[1] = 14;
    ((uint8_t *)&m->samples[0].repeatLength)[0] = 0;
    ((uint8_t *)&m->samples[0].repeatLength)[1] = 42;
    m->samples[1].lenarr[1] = 0;
    setCell(0, 0, 1, 428, 9, 1);
    MOD_LoadEx(m, blocks);
    SPU_VOICES[0].sampleRepeatAddr = 0x1234;
    MOD_Poll();
    uint16_t start = SPU_VOICES[0].sampleStartAddr, repeat = SPU_VOICES[0].sampleRepeatAddr;
    ramsyscall_printf("offset_into_loop: start %04x, repeat %04x\n", start, repeat);
    cester_assert_uint_eq(0x1040 >> 3, start);
    cester_assert_uint_eq(0x1020 >> 3, repeat);
)

CESTER_TEST(modplayer_music_volume, test_instance,
    // Setting the music volume rescales the held note, and leaves the
    // channel's own volume alone: 63 * 256 * 32768 / 65536 is 8064.
    buildModule();
    setCell(0, 0, 1, 428, 0, 0);
    playThroughRow(0);
    MOD_SetMusicVolume(32768);
    unsigned channel = MOD_GetChannelVolume(0);
    uint16_t left = SPU_VOICES[0].volumeLeft, right = SPU_VOICES[0].volumeRight;
    MOD_SetMusicVolume(16384);
    unsigned after = MOD_GetChannelVolume(0);
    uint16_t restored = SPU_VOICES[0].volumeLeft;
    ramsyscall_printf("music_volume: channel %u, voice %u %u, then %u, %u\n", channel, left, right, after, restored);
    cester_assert_uint_eq(63, channel);
    cester_assert_uint_eq(8064, left);
    cester_assert_uint_eq(8064, right);
    cester_assert_uint_eq(63, after);
    cester_assert_uint_eq(4032, restored);
)

CESTER_TEST(modplayer_arpeggio_returns, test_instance,
    // C-2 with 047, then an empty row. The format says the arpeggio ends with
    // the original note: periods 428, 339 and 285 are 769, 971 and 1155.
    static const uint16_t expected[9] = {769, 971, 1155, 769, 971, 1155, 769, 769, 769};
    uint16_t rates[9];
    buildModule();
    setCell(0, 0, 1, 428, 0, 0x47);
    ratesFromStart("arpeggio_returns", rates, 9);
    for (unsigned i = 0; i < 9; i++) cester_assert_uint_eq(expected[i], rates[i]);
)

CESTER_TEST(modplayer_vibrato_returns, test_instance,
    // C-2 with 44F, then an empty row, which plays at the note's own rate.
    uint16_t rates[8];
    buildModule();
    setCell(0, 0, 1, 428, 4, 0x4f);
    ratesFromStart("vibrato_returns", rates, 8);
    cester_assert_uint_eq(769, rates[0]);
    cester_assert_uint_ne(769, rates[5]);
    cester_assert_uint_eq(769, rates[6]);
    cester_assert_uint_eq(769, rates[7]);
)

CESTER_TEST(modplayer_loop_start, test_instance,
    // E60 on row 2 and E62 on row 4: rows 2 to 4 are played three times.
    static const uint8_t expected[12] = {0, 1, 2, 3, 4, 2, 3, 4, 2, 3, 4, 5};
    uint8_t rows[12];
    buildModule();
    setCell(2, 0, 0, 0, 0xe, 0x60);
    setCell(4, 0, 0, 0, 0xe, 0x62);
    rowsFromStart("loop_start", rows, 12);
    for (unsigned i = 0; i < 12; i++) cester_assert_uint_eq(expected[i], rows[i]);
)

CESTER_TEST(modplayer_loop_default_start, test_instance,
    // Without an E60 the loop goes back to the top of the pattern, here with
    // the E62 on two channels, which is still one loop.
    static const uint8_t expected[16] = {0, 1, 2, 3, 4, 0, 1, 2, 3, 4, 0, 1, 2, 3, 4, 5};
    uint8_t rows[16];
    buildModule();
    setCell(4, 0, 0, 0, 0xe, 0x62);
    rowsFromStart("loop_default_start", rows, 16);
    for (unsigned i = 0; i < 16; i++) cester_assert_uint_eq(expected[i], rows[i]);
    setCell(4, 2, 0, 0, 0xe, 0x62);
    rowsFromStart("loop_two_channels", rows, 16);
    for (unsigned i = 0; i < 16; i++) cester_assert_uint_eq(expected[i], rows[i]);
)

CESTER_TEST(modplayer_loop_start_next_pattern, test_instance,
    // A loop start doesn't carry over to the next pattern: E60 on row 6, and
    // D00 there, then E61 on row 3, which goes back to row 0.
    static const uint8_t expected[13] = {0, 1, 2, 3, 0, 1, 2, 3, 4, 5, 6, 0, 1};
    uint8_t rows[17];
    buildModuleWith(4, 2);
    setCell(3, 0, 0, 0, 0xe, 0x61);
    setCell(6, 0, 0, 0, 0xe, 0x60);
    setCell(6, 1, 0, 0, 0xd, 0x00);
    rowsFromStart("loop_start_next_pattern", rows, 17);
    for (unsigned i = 0; i < 13; i++) cester_assert_uint_eq(expected[i], rows[i]);
    cester_assert_uint_eq(3, rows[14]);
    cester_assert_uint_eq(0, rows[15]);
    cester_assert_uint_eq(1, rows[16]);
)

CESTER_TEST(modplayer_loop_cut_short, test_instance,
    // A loop left by a pattern change is over: E62 and D00 on row 1 of the
    // first pattern, then E62 on row 3 of the second one, rows 64 and up here,
    // which plays them three times. So does a program's jump out of a loop.
    static const uint8_t expected[15] = {0, 1, 64, 65, 66, 67, 64, 65, 66, 67, 64, 65, 66, 67, 68};
    uint8_t rows[15];
    buildModuleWith(4, 2);
    ((struct MODFileFormat *)s_module)->patternTable[1] = 1;
    setCell(1, 0, 0, 0, 0xe, 0x62);
    setCell(1, 1, 0, 0, 0xd, 0x00);
    setCell(64 + 3, 0, 0, 0, 0xe, 0x62);
    rowsFromStart("loop_cut_short", rows, 15);
    for (unsigned i = 0; i < 15; i++) cester_assert_uint_eq(expected[i], rows[i]);
    rowsFromStart("loop_cut_short, first pass", rows, 7);
    MOD_NextOrder = 1;
    MOD_ChangeOrderNextTick = 1;
    unsigned plays = 0;
    for (unsigned i = 0; i < 13; i++) {
        MOD_Poll();
        if (MOD_RowPointer == cell(67, 0)) plays++;
        for (unsigned t = 0; t < 5; t++) MOD_Poll();
    }
    ramsyscall_printf("loop_cut_short: row 67 plays %u times after the jump\n", plays);
    cester_assert_uint_eq(3, plays);
)

CESTER_TEST(modplayer_relocate_down, test_instance,
    // The use modplayer.h gives: relocate to the start of the buffer the file
    // was loaded in. The order table comes 952 bytes into it, so this moves
    // the song down, and it has to play on from its new place.
    uint8_t *order = s_module + 952;
    buildModule();
    setCell(0, 0, 1, 428, 0, 0);
    setCell(1, 0, 1, 214, 0, 0);
    loadModule();
    MOD_Poll();
    const uint8_t *row0 = MOD_RowPointer - (order - s_module);
    MOD_Relocate(s_module);
    int moved = MOD_ModuleData == s_module;
    int rowMoved = MOD_RowPointer == row0;
    __builtin_memset(s_module + 132 + 4 * 0x100, 0xff, 952);
    for (unsigned i = 0; i < 6; i++) MOD_Poll();
    ramsyscall_printf("relocate_down: data %p, row %p, buffer %p\n", MOD_ModuleData, MOD_RowPointer, s_module);
    cester_assert_int_eq(1, moved);
    cester_assert_int_eq(1, rowMoved);
    cester_assert_int_eq(214, s_channelData[0].period);
)

CESTER_TEST(modplayer_stereo_eight_channels, test_instance,
    // The format puts channels 1 and 4 on the left and 2 and 3 on the right,
    // and 5 to 8 the same way: L R R L L R R L.
    buildModuleWith(8, 1);
    for (unsigned c = 0; c < 8; c++) setCell(0, c, 1, 428, 0, 0);
    MOD_Stereo = 1;
    playThroughRow(0);
    MOD_Stereo = 0;
    uint32_t left = 0, right = 0;
    for (unsigned c = 0; c < 8; c++) {
        if (SPU_VOICES[c].volumeLeft) left |= 1 << c;
        if (SPU_VOICES[c].volumeRight) right |= 1 << c;
    }
    ramsyscall_printf("stereo_eight_channels: left %02x, right %02x\n", left, right);
    cester_assert_uint_eq(0x99, left);
    cester_assert_uint_eq(0x66, right);
)

CESTER_TEST(modplayer_jump_and_break, test_instance,
    // B05 and D10 on the same row go to order 5, row 10. A break alone goes
    // to the next order, and its parameter is decimal: D32 is row 32.
    buildModuleWith(4, 8);
    setCell(0, 0, 0, 0, 0xb, 0x05);
    setCell(0, 1, 0, 0, 0xd, 0x10);
    setCell(10, 0, 0, 0, 0xd, 0x32);
    playThroughRow(1);
    unsigned order1 = MOD_CurrentOrder, row1 = (MOD_RowPointer - cell(0, 0)) / 16;
    for (unsigned i = 0; i < 6; i++) MOD_Poll();
    unsigned order2 = MOD_CurrentOrder, row2 = (MOD_RowPointer - cell(0, 0)) / 16;
    ramsyscall_printf("jump_and_break: order %u row %u, then order %u row %u\n", order1, row1, order2, row2);
    // The poll that plays row 10 has already moved on to the next order.
    cester_assert_uint_eq(6, order1);
    cester_assert_uint_eq(10, row1);
    cester_assert_uint_eq(6, order2);
    cester_assert_uint_eq(32, row2);
)

CESTER_TEST(modplayer_program_jump, test_instance,
    // MOD_NextOrder and MOD_NextRow are the order and the row to play next.
    buildModuleWith(4, 8);
    playThroughRow(3);
    MOD_NextOrder = 5;
    MOD_NextRow = 32;
    MOD_ChangeOrderNextTick = MOD_ChangeRowNextTick = 1;
    MOD_Tick = MOD_Speed;
    MOD_Poll();
    unsigned order = MOD_CurrentOrder, row = (MOD_RowPointer - cell(0, 0)) / 16;
    ramsyscall_printf("program_jump: order %u row %u\n", order, row);
    cester_assert_uint_eq(5, order);
    cester_assert_uint_eq(32, row);
)

CESTER_TEST(modplayer_sound_effect_during_poll, test_instance,
    // A poll from an interrupt in the middle of a sound effect plays the music
    // at the music volume, here 0; the effect is at 63 * 256 / 4 = 4032.
    buildModule();
    setCell(0, 0, 1, 428, 0xc, 0x20);
    MOD_SetMusicVolume(0);
    loadModule();
    s_waitHook = pollHook;
    MOD_PlaySoundEffect(10, 0, 12, 63);
    int16_t music = SPU_VOICES[0].volumeLeft, effect = SPU_VOICES[10].volumeLeft;
    MOD_SetMusicVolume(16384);
    ramsyscall_printf("sound_effect_during_poll: music %d, effect %d\n", music, effect);
    cester_assert_int_eq(0, music);
    cester_assert_int_eq(4032, effect);
)

CESTER_TEST(modplayer_cut_at_tick_0, test_instance,
    // EC0: "with x=0, nothing is heard".
    buildModule();
    setCell(0, 0, 1, 428, 0xe, 0xc0);
    playThroughRow(0);
    cester_assert_uint_eq(0, MOD_GetChannelVolume(0));
    cester_assert_uint_eq(0, SPU_VOICES[0].volumeLeft);
)

CESTER_TEST(modplayer_note_delay, test_instance,
    // ED3 starts the row's note on tick 3, and until then the previous one
    // plays on at its own rate. ED0 starts it on tick 0, and ED6 at speed 6
    // never does. Period 214 is 1539.
    static const uint8_t expected[13] = {1, 1, 1, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3};
    static const uint16_t rates[6] = {769, 769, 769, 1539, 1539, 1539};
    uint8_t keyOns[19];
    buildModule();
    setCell(0, 0, 1, 428, 0, 0);
    setCell(1, 0, 1, 214, 0xe, 0xd3);
    setCell(2, 0, 1, 428, 0xe, 0xd0);
    setCell(3, 0, 1, 428, 0xe, 0xd6);
    keyOnsAfterRow0("note_delay", keyOns, 19);
    for (unsigned i = 0; i < 13; i++) cester_assert_uint_eq(expected[i], keyOns[i]);
    cester_assert_uint_eq(3, keyOns[18]);
    playThroughRow(1);
    for (unsigned i = 0; i < 6; i++) {
        uint16_t rate = SPU_VOICES[0].sampleRate;
        cester_assert_uint_eq(rates[i], rate);
        MOD_Poll();
    }
)

CESTER_TEST(modplayer_check_channels, test_instance,
    // The SPU has 24 voices: a module with more channels is refused.
    buildModule();
    struct MODFileFormat *m = (struct MODFileFormat *)s_module;
    unsigned hit4 = MOD_Check(m);
    m->signature[1] = 'M';
    m->signature[2] = '2';
    m->signature[3] = '4';
    unsigned hm24 = MOD_Check(m);
    m->signature[3] = '5';
    unsigned hm25 = MOD_Check(m);
    unsigned loaded = MOD_LoadEx(m, (const uint8_t *)-1);
    ramsyscall_printf("check_channels: HIT4 %u, HM24 %u, HM25 %u, loaded %u\n", hit4, hm24, hm25, loaded);
    cester_assert_uint_eq(4, hit4);
    cester_assert_uint_eq(24, hm24);
    cester_assert_uint_eq(0, hm25);
    cester_assert_uint_eq(0, loaded);
)

CESTER_TEST(modplayer_fine_slide_limits, test_instance,
    // E1F and E2F on every row stop at the ends of the period table, 108 and
    // 907 over all finetunes, where 1xx and 2xx stop too.
    buildModule();
    setCell(0, 0, 1, 428, 0, 0);
    for (unsigned r = 1; r < 32; r++) setCell(r, 0, 0, 0, 0xe, 0x1f);
    playThroughRow(31);
    int up = s_channelData[0].period;
    buildModule();
    setCell(0, 0, 1, 428, 0, 0);
    for (unsigned r = 1; r < 40; r++) setCell(r, 0, 0, 0, 0xe, 0x2f);
    playThroughRow(39);
    int down = s_channelData[0].period;
    ramsyscall_printf("fine_slide_limits: up %d, down %d\n", up, down);
    cester_assert_int_eq(108, up);
    cester_assert_int_eq(907, down);
)

CESTER_TEST(modplayer_arpeggio_past_b3, test_instance,
    // An arpeggio from B-3, the last note, stays on it: period 113 is 2915.
    uint16_t rates[3];
    buildModule();
    setCell(0, 0, 1, 113, 0, 0x47);
    ratesFromStart("arpeggio_past_b3", rates, 3);
    for (unsigned i = 0; i < 3; i++) cester_assert_uint_eq(2915, rates[i]);
)

CESTER_TEST(modplayer_period_off_table, test_instance,
    // Periods that aren't in the table play its nearest note: 1712, C-0,
    // plays C-1, 100 plays B-3, and 427 plays C-2.
    static const uint16_t periods[4] = {1712, 100, 427, 405};
    static const uint16_t expected[4] = {856, 113, 428, 404};
    for (unsigned i = 0; i < 4; i++) {
        buildModule();
        setCell(0, 0, 1, periods[i], 0, 0);
        playThroughRow(0);
        int period = s_channelData[0].period;
        ramsyscall_printf("period_off_table: %u plays %d\n", periods[i], period);
        cester_assert_int_eq(expected[i], period);
    }
)

CESTER_TEST(modplayer_slide_volume_target, test_instance,
    // 501 with a note slides to that note, at the speed of the last 3xx, and
    // doesn't restart the sample. 304 takes 428 to 408 on the row's 5 later
    // ticks, 501 goes on to 388, and the volume drops from 63 to 58.
    buildModule();
    setCell(0, 0, 1, 428, 0, 0);
    setCell(1, 0, 0, 404, 3, 0x04);
    setCell(2, 0, 0, 214, 5, 0x01);
    playThroughRow(2);
    int before = s_channelData[0].period;
    for (unsigned i = 0; i < 5; i++) MOD_Poll();
    int after = s_channelData[0].period;
    unsigned keyOns = MOD_GetChannelKeyOns(0), volume = MOD_GetChannelVolume(0);
    ramsyscall_printf("slide_volume_target: %d, then %d, key-ons %u, volume %u\n", before, after, keyOns, volume);
    cester_assert_int_eq(408, before);
    cester_assert_int_eq(388, after);
    cester_assert_uint_eq(1, keyOns);
    cester_assert_uint_eq(58, volume);
)

CESTER_TEST(modplayer_slide_without_target, test_instance,
    // 304 on a channel that never had a target has nowhere to slide to.
    buildModule();
    setCell(0, 0, 1, 428, 0, 0);
    for (unsigned r = 1; r < 32; r++) setCell(r, 0, 0, 0, 3, 0x10);
    playThroughRow(31);
    MOD_Poll();
    int period = s_channelData[0].period;
    ramsyscall_printf("slide_without_target: %d\n", period);
    cester_assert_int_eq(428, period);
)

CESTER_TEST(modplayer_slide_first_note, test_instance,
    // 304 with a channel's first note: there is nothing to slide from, so the
    // note starts at its target. An arpeggio or a vibrato on a channel that
    // never played does nothing.
    buildModule();
    setCell(0, 0, 1, 428, 3, 0x04);
    setCell(0, 1, 0, 0, 0, 0x47);
    setCell(0, 2, 0, 0, 4, 0x4f);
    playThroughRow(0);
    for (unsigned i = 0; i < 6; i++) MOD_Poll();
    unsigned keyOns = MOD_GetChannelKeyOns(0);
    int period = s_channelData[0].period;
    uint16_t rate = SPU_VOICES[0].sampleRate;
    ramsyscall_printf("slide_first_note: key-ons %u, period %d, rate %u\n", keyOns, period, rate);
    cester_assert_uint_eq(1, keyOns);
    cester_assert_int_eq(428, period);
    cester_assert_uint_eq(769, rate);
)
