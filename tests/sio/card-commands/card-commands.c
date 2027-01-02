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

// Memory card commands that change nothing on the card: the whole reply to a
// sector read, sector numbers past the end, the ID command, codes that are no
// command, and the time of each /ACK.
//
// What a card does past the plain read depends on the card, so the test looks
// at it first and checks the two classes that were measured:
//   - third-party, 64 KiB: does not know the ID command, has FLAG bit 5 clear
//     and returns sector 0 for sector 200h. Three cards, all alike.
//   - PocketStation: knows the ID command, and answers the low byte of the
//     sector number with 00h.
// Any other card, an original Sony one included, gets the read checked and the
// rest printed. The write command is never sent.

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

#ifndef CARD_PORT
#define CARD_PORT 0
#endif

CESTER_BODY(
    static int s_interruptsWereEnabled;
    static uint16_t s_t2Mode;

    enum { UNKNOWN, THIRD_PARTY, POCKETSTATION };
    static const char *const s_classNames[] = {"unknown", "third-party 64 KiB", "PocketStation"};
    static int s_class;

    #define NOT_CHECKED(what) ramsyscall_printf("NOT CHECKED on this card: %s\n", what)

    // The end byte of a sector read.
    #define END 139

    static void card(uint8_t command, unsigned sector, int n) {
        uint8_t out[SIO0_MAX_FRAME];
        int i;
        for (i = 0; i < n; i++) out[i] = 0;
        out[0] = 0x81;
        out[1] = command;
        if (n > 5) {
            out[4] = sector >> 8;
            out[5] = sector;
        }
        sio0Frame(CARD_PORT, out, n, 60000);
        sio0Wait(SIO0_CYCLES_PER_MS);
    }

    static int acked(int n) {
        int i = 0;
        while (i < n && s_ack[i] >= 0) i++;
        return i;
    }

    static int classify(void) {
        uint8_t first[128];
        int i;
        int alias = 1;
        int answersId;
        card(0x53, 0, 12);
        answersId = s_rx[2] == 0x5a;
        card(0x52, 0x013f, 148);
        if (s_rx[END] != 0x47) return UNKNOWN;
        if (answersId) return s_rx[5] == 0x00 ? POCKETSTATION : UNKNOWN;
        if (s_rx[1] & 0x20) return UNKNOWN;
        card(0x52, 0, 148);
        for (i = 0; i < 128; i++) first[i] = s_rx[10 + i];
        card(0x52, 0x0200, 148);
        for (i = 0; i < 128; i++) alias &= first[i] == s_rx[10 + i];
        // The emulator's card has 128 KiB. It is counted here so its cases run.
        return (alias && first[0] == 'M') || PCSX_TESTS ? THIRD_PARTY : UNKNOWN;
    }

    static int isRefused(uint8_t code) {
        int ok;
        int n;
        card(code, 0, 8);
        ramsyscall_printf("code %02x, ", code);
        sio0Print("reply", 0, 8);
        ok = s_ack[0] >= 0 && s_ack[1] < 0 && (s_rx[1] & 0xf7) == 0x00;
        for (n = 2; n < 8; n++) ok = ok && s_ack[n] < 0 && s_rx[n] == 0xff;
        return ok;
    }

    static int sum(void) {
        int x = 0;
        int i;
        for (i = 8; i < END; i++) x ^= s_rx[i];
        return x;
    }
)

CESTER_BEFORE_ALL(card_commands,
    s_interruptsWereEnabled = enterCriticalSection();
    IMASK = 0;
    IREG = 0;
    s_t2Mode = SIO0_T2_MODE;
    SIO0_T2_MODE = 0;
    // A card that was just inserted can miss the first access.
    card(0x52, 0, 12);
    s_class = classify();
    ramsyscall_printf("card class: %s\n", s_classNames[s_class]);
)

CESTER_AFTER_ALL(card_commands,
    SIO0_T2_MODE = s_t2Mode;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

// The reply up to the end byte is the same on every card. On the known ones
// only bit 3 of the FLAG byte, the new card flag, may be set.
CESTER_TEST(read_sector, card_commands,
    card(0x52, 0x013f, 156);
    sio0Print("read 13Fh, start", 1, 12);
    if (s_class != UNKNOWN) cester_assert_uint_eq(0x00, s_rx[1] & 0xf7);
    cester_assert_uint_eq(0x5a, s_rx[2]);
    cester_assert_uint_eq(0x5d, s_rx[3]);
    cester_assert_uint_eq(0x5c, s_rx[6]);
    cester_assert_uint_eq(0x5d, s_rx[7]);
    cester_assert_uint_eq(0x01, s_rx[8]);
    cester_assert_uint_eq(0x3f, s_rx[9]);
    cester_assert_uint_eq(0x00, sum());
    cester_assert_uint_eq(0x47, s_rx[END]);
    cester_assert_int_ge(acked(156), END);
)

// The end byte is the last one of a PocketStation, which does not acknowledge
// it. The third-party cards do, and send eight more bytes of 5Ch, the last
// one without /ACK.
CESTER_MAYBE_TEST(bytes_after_the_end, card_commands,
    int i;
    card(0x52, 0x013f, 156);
    sio0Print("read 13Fh, end", 136, 156);
    cester_assert_uint_eq(0x47, s_rx[END]);
    if (s_class == UNKNOWN) {
        NOT_CHECKED("bytes after the end byte");
    } else if (s_class == POCKETSTATION) {
        cester_assert_int_eq(END, acked(156));
    } else {
        cester_assert_int_eq(END + 8, acked(156));
        for (i = 1; i <= 8; i++) cester_assert_uint_eq(0x5c, s_rx[END + i]);
        cester_assert_uint_eq(0xff, s_rx[END + 9]);
    }
)

// A third-party card keeps the low ten bits of a sector number, confirms that
// number and sends that sector. The PocketStation sends FFh for the confirmed
// number and nothing after it.
CESTER_MAYBE_TEST(sector_past_the_end, card_commands,
    static const uint16_t sectors[] = {0x0401, 0x0801, 0xfc01};
    uint8_t expected[128];
    unsigned i;
    int n;
    card(0x52, 0x0001, 148);
    cester_assert_uint_eq(0x47, s_rx[END]);
    for (n = 0; n < 128; n++) expected[n] = s_rx[10 + n];
    // Sector 0 starts with "MC", so it is not the one that comes back.
    if (s_class != UNKNOWN) cester_assert_true(expected[0] != 'M');
    for (i = 0; i < 3; i++) {
        int same = 1;
        card(0x52, sectors[i], 148);
        ramsyscall_printf("sector %04x, ", sectors[i]);
        sio0Print("reply", 1, 14);
        if (s_class == UNKNOWN) {
            NOT_CHECKED("sector past the end");
            continue;
        }
        cester_assert_uint_eq(0x5c, s_rx[6]);
        cester_assert_uint_eq(0x5d, s_rx[7]);
        if (s_class == POCKETSTATION) {
            cester_assert_uint_eq(0xff, s_rx[8]);
            cester_assert_uint_eq(0xff, s_rx[9]);
            cester_assert_int_eq(9, acked(148));
        } else {
            cester_assert_uint_eq(0x00, s_rx[8]);
            cester_assert_uint_eq(0x01, s_rx[9]);
            for (n = 0; n < 128; n++) same &= s_rx[10 + n] == expected[n];
            cester_assert_true(same);
            cester_assert_uint_eq(0x00, sum());
            cester_assert_uint_eq(0x47, s_rx[END]);
        }
    }
)

// The PocketStation returns the four bytes documented for original cards. On
// the third-party cards 53h is one more code that is no command.
CESTER_TEST(get_id, card_commands,
    static const uint8_t id[] = {0x5a, 0x5d, 0x5c, 0x5d, 0x04, 0x00, 0x00, 0x80};
    int i;
    card(0x53, 0, 12);
    sio0Print("53h", 1, 12);
    if (s_class == UNKNOWN) {
        NOT_CHECKED("reply to 53h");
    } else if (s_class == POCKETSTATION) {
        for (i = 0; i < 8; i++) cester_assert_uint_eq(id[i], s_rx[2 + i]);
        cester_assert_int_eq(9, acked(12));
    } else {
        cester_assert_int_eq(1, acked(12));
        cester_assert_uint_eq(0x00, s_rx[1] & 0xf7);
        for (i = 2; i < 12; i++) cester_assert_uint_eq(0xff, s_rx[i]);
    }
)

// A third-party card answers a code that is no command with the FLAG byte
// without /ACK, and nothing after it. The next read works again. Other cards
// have commands of their own, so nothing is sent to them.
CESTER_TEST(unknown_command, card_commands,
    static const uint8_t codes[] = {0x00, 0x42, 0x50, 0x51, 0x54, 0x56, 0x72, 0xff};
    unsigned i;
    if (s_class != THIRD_PARTY) {
        NOT_CHECKED("unknown commands");
        return;
    }
    for (i = 0; i < sizeof(codes); i++) {
        int refused = isRefused(codes[i]);
        cester_assert_true(refused);
    }
    card(0x52, 0, 148);
    cester_assert_uint_eq(0x47, s_rx[END]);
)

// The PocketStation's version command is one more unknown code there.
CESTER_MAYBE_TEST(unknown_command_58h, card_commands,
    int refused;
    if (s_class != THIRD_PARTY) {
        NOT_CHECKED("unknown command 58h");
        return;
    }
    refused = isRefused(0x58);
    cester_assert_true(refused);
)

// Cycles from the write of a byte to IRQ7, over eight sector reads. The eight
// bits take 1,088 of them. After the seventh byte, the one that gets 5Ch, the
// PocketStation takes about 29,400. No upper limit is set there, except that
// an /ACK after more than 60,000 counts as missing.
CESTER_MAYBE_TEST(ack_times, card_commands,
    int low = 0x7fffffff;
    int high = 0;
    int low7 = 0x7fffffff;
    int high7 = 0;
    int count = 0;
    int missing = 0;
    int i;
    int n;
    for (i = 0; i < 8; i++) {
        card(0x52, i * 0x21, END + 1);
        for (n = 0; n < END; n++) {
            int t = s_ack[n];
            if (t < 0) {
                missing++;
            } else if (n == 6) {
                if (t < low7) low7 = t;
                if (t > high7) high7 = t;
            } else {
                if (t < low) low = t;
                if (t > high) high = t;
                count++;
            }
        }
    }
    ramsyscall_printf("/ACK after %d to %d cycles (%d bytes), after byte 7 %d to %d, missing %d\n", low, high, count,
                      low7, high7, missing);
    cester_assert_int_eq(0, missing);
    if (s_class == UNKNOWN) {
        NOT_CHECKED("times");
        return;
    }
    cester_assert_int_gt(low, 1400);
    if (s_class == POCKETSTATION) {
        cester_assert_int_lt(high, 2300);
        cester_assert_int_gt(low7, 20000);
    } else {
        cester_assert_int_lt(high, 1850);
        cester_assert_int_lt(high7, 1850);
    }
)
