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

// The write command of a memory card: the reply to a good write, a wrong
// checksum, a sector number past the end and a frame that stops early, what
// each of them leaves in the sector, and the FLAG byte afterwards.
//
// THIS TEST WRITES TO THE CARD IN SLOT 2, sector 3Fh, which no file uses, and
// puts its contents back. A card that knows the ID command 53h, which is an
// original one or a PocketStation, is left alone.
//
// Only the good write is checked on any other card. The rest was measured on
// one third-party 64 KiB card, and is checked on a card of that kind: one that
// has FLAG bit 5 clear, returns sector 0 for sector 200h, and acknowledges the
// end byte of a read. Other cards are known to send 4Eh for a wrong checksum.

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "tests/sio/sio0-frame.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
    static int s_interruptsWereEnabled;
    static uint16_t s_t2Mode;
    static int s_ready;
    static int s_known;
    static uint8_t s_original[128];
    static uint8_t s_data[128];
    static uint8_t s_out[SIO0_MAX_FRAME];

    #define NOT_CHECKED(why) ramsyscall_printf("NOT CHECKED: %s\n", why)
    #define OTHER_CARD "not the kind of card this was measured on"

    #define SECTOR 0x3f
    // Where the checksum goes in a write, and the end byte of a read.
    #define CHECKSUM 134
    #define END 139

    static void card(uint8_t command, unsigned sector, int n) {
        s_out[0] = 0x81;
        s_out[1] = command;
        s_out[2] = 0;
        s_out[3] = 0;
        s_out[4] = sector >> 8;
        s_out[5] = sector;
        sio0Frame(1, s_out, n, 40000);
        sio0Wait(20 * SIO0_CYCLES_PER_MS);
    }

    // Reads the sector into s_data. Returns the FLAG byte, or -1.
    static int readSector(unsigned sector) {
        int i;
        int x = 0;
        for (i = 6; i < SIO0_MAX_FRAME; i++) s_out[i] = 0;
        card(0x52, sector, 148);
        for (i = 8; i < END; i++) x ^= s_rx[i];
        if (x != 0 || s_rx[END] != 0x47) return -1;
        for (i = 0; i < 128; i++) s_data[i] = s_rx[10 + i];
        return s_rx[1];
    }

    static int readBack(void) { return readSector(SECTOR); }

    // Bytes in which s_data differs from the original contents.
    static int changed(void) {
        int n = 0;
        int i;
        for (i = 0; i < 128; i++) n += s_data[i] != s_original[i];
        return n;
    }

    static uint8_t s_pattern[128];

    // A good write of a pattern without a byte of 80h or FFh.
    static void writePattern(void) {
        int i;
        int x = SECTOR;
        for (i = 0; i < 128; i++) {
            s_pattern[i] = (i * 37 + 11) & 0x7f;
            s_out[6 + i] = s_pattern[i];
            x ^= s_pattern[i];
        }
        s_out[CHECKSUM] = x;
        for (i = CHECKSUM + 1; i < SIO0_MAX_FRAME; i++) s_out[i] = 0;
        card(0x57, SECTOR, 148);
    }

    // Bytes in which s_data differs from the pattern.
    static int offPattern(void) {
        int n = 0;
        int i;
        for (i = 0; i < 128; i++) n += s_data[i] != s_pattern[i];
        return n;
    }

    // Writes the original contents with bit 0 of byte 5 xored with flip. The
    // checksum is right for the sector number checksumSector, xored with wrong.
    static void writeSector(const char *what, unsigned sector, unsigned checksumSector, int wrong, int flip) {
        int i;
        int x = (checksumSector >> 8) ^ (checksumSector & 0xff) ^ wrong;
        for (i = 0; i < 128; i++) {
            s_out[6 + i] = s_original[i] ^ (i == 5 ? flip : 0);
            x ^= s_out[6 + i];
        }
        s_out[CHECKSUM] = x;
        for (i = CHECKSUM + 1; i < SIO0_MAX_FRAME; i++) s_out[i] = 0;
        card(0x57, sector, 148);
        sio0Print(what, CHECKSUM - 1, 148);
    }

    static int acked(void) {
        int n = 0;
        while (n < 148 && s_ack[n] >= 0) n++;
        return n;
    }

    // 5Ch, 5Dh and the end byte 47h.
    static int wasGood(void) {
        return s_rx[CHECKSUM + 1] == 0x5c && s_rx[CHECKSUM + 2] == 0x5d && s_rx[CHECKSUM + 3] == 0x47;
    }
)

CESTER_BEFORE_ALL(card_write,
    int i;
    s_interruptsWereEnabled = enterCriticalSection();
    IMASK = 0;
    IREG = 0;
    s_t2Mode = SIO0_T2_MODE;
    SIO0_T2_MODE = 0;
    for (i = 0; i < SIO0_MAX_FRAME; i++) s_out[i] = 0;
    card(0x52, 0, 12);
    card(0x53, 0, 12);
    if (s_rx[2] != 0x5a) {
        int flag = readSector(0);
        int alias = flag >= 0 && !(flag & 0x20) && s_data[0] == 'M' && s_ack[END] >= 0;
        for (i = 0; i < 128; i++) s_original[i] = s_data[i];
        flag = readSector(0x200);
        s_known = alias && flag >= 0 && changed() == 0;
        s_ready = readBack() >= 0;
        for (i = 0; i < 128; i++) s_original[i] = s_data[i];
    }
    ramsyscall_printf("card: %s, %s\n", s_ready ? "ready" : "none to write to, nothing written",
                      s_known ? "the measured kind" : "another kind");
)

CESTER_AFTER_ALL(card_write,
    SIO0_T2_MODE = s_t2Mode;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(card_is_ready, card_write,
    cester_assert_true(s_ready);
)

// The new card flag, bit 3, is set at power-up and stays through reads. Two
// bytes of a write command clear it, without a sector being touched.
CESTER_MAYBE_TEST(write_code_clears_new_card_flag, card_write,
    cester_assert_true(s_ready);
    if (!s_ready) return;
    if (!s_known) {
        NOT_CHECKED(OTHER_CARD);
        return;
    }
    int first = readBack();
    if (!(first & 0x08)) {
        NOT_CHECKED("the new card flag was clear already, the card needs a power cycle");
        return;
    }
    int second = readBack();
    card(0x57, SECTOR, 2);
    int ack = s_ack[1];
    int after = readBack();
    ramsyscall_printf("FLAG %02x, %02x, after 81h 57h %02x\n", first, second, after);
    cester_assert_int_eq(0x08, first);
    cester_assert_int_eq(0x08, second);
    cester_assert_true(ack >= 0);
    cester_assert_int_eq(0x00, after);
    cester_assert_int_eq(0, changed());
)

CESTER_TEST(good_write, card_write,
    int flag;
    cester_assert_true(s_ready);
    if (!s_ready) return;
    writeSector("good write", SECTOR, SECTOR, 0, 1);
    cester_assert_true(wasGood());
    flag = readBack();
    cester_assert_int_ge(flag, 0);
    cester_assert_int_eq(1, changed());
    writeSector("good write", SECTOR, SECTOR, 0, 0);
    cester_assert_true(wasGood());
    flag = readBack();
    cester_assert_int_ge(flag, 0);
    cester_assert_int_eq(0, changed());
)

// Seven bytes of 5Ch follow the end byte, the last one without /ACK.
CESTER_MAYBE_TEST(bytes_after_a_good_write, card_write,
    int i;
    cester_assert_true(s_ready);
    if (!s_ready) return;
    if (!s_known) {
        NOT_CHECKED(OTHER_CARD);
        return;
    }
    writeSector("good write", SECTOR, SECTOR, 0, 0);
    cester_assert_true(wasGood());
    cester_assert_int_eq(CHECKSUM + 10, acked());
    for (i = 4; i <= 10; i++) cester_assert_uint_eq(0x5c, s_rx[CHECKSUM + i]);
    cester_assert_uint_eq(0xff, s_rx[CHECKSUM + 11]);
)

// The card falls silent at a wrong checksum: no /ACK for it and no end byte.
// The data is in the sector all the same, and the next FLAG byte has no error
// bit.
CESTER_MAYBE_TEST(wrong_checksum_is_stored, card_write,
    int flag;
    int i;
    cester_assert_true(s_ready);
    if (!s_ready) return;
    if (!s_known) {
        NOT_CHECKED(OTHER_CARD);
        return;
    }
    writeSector("wrong checksum", SECTOR, SECTOR, 0xff, 1);
    cester_assert_int_eq(CHECKSUM, acked());
    for (i = CHECKSUM + 1; i < 148; i++) cester_assert_uint_eq(0xff, s_rx[i]);
    flag = readBack();
    cester_assert_int_eq(0x00, flag);
    cester_assert_int_eq(1, changed());
    writeSector("good write", SECTOR, SECTOR, 0, 0);
    flag = readBack();
    cester_assert_int_eq(0x00, flag);
    cester_assert_int_eq(0, changed());
)

// The top six bits of the sector number are dropped, and the card counts the
// checksum over what is left. A frame made for sector 43Fh therefore fails
// its checksum, and still lands in sector 3Fh.
CESTER_MAYBE_TEST(sector_past_the_end_wraps, card_write,
    int flag;
    cester_assert_true(s_ready);
    if (!s_ready) return;
    if (!s_known) {
        NOT_CHECKED(OTHER_CARD);
        return;
    }
    writeSector("sector 43Fh", 0x043f, 0x043f, 0, 1);
    cester_assert_int_eq(CHECKSUM, acked());
    flag = readBack();
    cester_assert_int_eq(0x00, flag);
    cester_assert_int_eq(1, changed());
    writeSector("sector 43Fh, checksum of 3Fh", 0x043f, SECTOR, 0, 0);
    cester_assert_true(wasGood());
    flag = readBack();
    cester_assert_int_eq(0x00, flag);
    cester_assert_int_eq(0, changed());
)

// A frame that stops after the sector number has erased the sector already.
// The first byte came back as 80h, the others as FFh.
CESTER_MAYBE_TEST(abandoned_write_erases, card_write,
    int flag;
    int i;
    int erased = 0;
    cester_assert_true(s_ready);
    if (!s_ready) return;
    if (!s_known) {
        NOT_CHECKED(OTHER_CARD);
        return;
    }
    writePattern();
    flag = readBack();
    cester_assert_int_eq(0x00, flag);
    cester_assert_int_eq(0, offPattern());
    card(0x57, SECTOR, 6);
    flag = readBack();
    cester_assert_int_eq(0x00, flag);
    for (i = 1; i < 128; i++) erased += s_data[i] == 0xff;
    ramsyscall_printf("after six bytes of a write: %02x %02x %02x %02x, %d bytes of FFh\n", s_data[0], s_data[1],
                      s_data[2], s_data[3], erased);
    cester_assert_int_eq(127, erased);
    cester_assert_int_eq(128, offPattern());
    writeSector("good write", SECTOR, SECTOR, 0, 0);
    cester_assert_true(wasGood());
    flag = readBack();
    cester_assert_int_eq(0x00, flag);
    cester_assert_int_eq(0, changed());
)
