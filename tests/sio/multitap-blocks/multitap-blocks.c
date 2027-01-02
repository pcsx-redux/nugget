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

// The bytes sent inside a long read of a multitap (SCPH-1070), and what they
// do to the next access. A long read is asked for with 01h in the third byte
// of the read before it. It has the tap's own ID and then a block of eight
// bytes per slot, and the first byte sent in each block is that slot's
// command.
//
// Needs a multitap on port 1 with a controller and a memory card in slot A
// and no controller in slots B to D. Measured with a neGcon in slot A. What a
// controller in slot B, C or D changes was not measured.

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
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

    enum Reply { DIRECT, LONG, GARBAGE, NONE };

    static enum Reply readPads(uint8_t request, const uint8_t *commands) {
        uint8_t out[35];
        int i;
        for (i = 0; i < 35; i++) out[i] = 0;
        out[0] = 0x01;
        out[1] = 0x42;
        out[2] = request;
        if (commands) {
            for (i = 0; i < 4; i++) out[3 + 8 * i] = commands[i];
        }
        sio0Frame(0, out, 35, 12000);
        sio0Wait(16 * SIO0_CYCLES_PER_MS);
        if (s_ack[0] < 0) return NONE;
        if (s_rx[1] != 0x80 || s_rx[2] != 0x5a) return DIRECT;
        return s_ack[3] < 0 ? GARBAGE : LONG;
    }

    // Four reads that all ask for a long one, after two that do not. Returns
    // the four replies as digits.
    static int sequence(uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
        uint8_t commands[4] = {a, b, c, d};
        int digits = 0;
        int i;
        readPads(0, 0);
        readPads(0, 0);
        for (i = 0; i < 4; i++) digits = digits * 10 + readPads(1, commands);
        ramsyscall_printf("commands %02x %02x %02x %02x: replies %04d, ", a, b, c, d, digits);
        sio0Print("last", 1, 12);
        return digits;
    }
)

CESTER_BEFORE_ALL(multitap_blocks,
    s_interruptsWereEnabled = enterCriticalSection();
    IMASK = 0;
    IREG = 0;
    s_t2Mode = SIO0_T2_MODE;
    SIO0_T2_MODE = 0;
)

CESTER_AFTER_ALL(multitap_blocks,
    readPads(0, 0);
    readPads(0, 0);
    SIO0_T2_MODE = s_t2Mode;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

// The setup, and the two kinds of reply. The slot A block starts with the ID
// a direct read returns, and an empty slot is filled with FFh.
CESTER_TEST(long_read, multitap_blocks,
    static const uint8_t commands[4] = {0x42, 0x42, 0x42, 0x42};
    int i;
    int id;
    int reply;
    readPads(0, 0);
    readPads(0, 0);
    reply = readPads(1, commands);
    cester_assert_int_eq(DIRECT, reply);
    sio0Print("direct", 1, 12);
    id = s_rx[1];
    cester_assert_uint_eq(0x5a, s_rx[2]);
    reply = readPads(0, commands);
    cester_assert_int_eq(LONG, reply);
    sio0Print("long", 1, 35);
    cester_assert_uint_eq(id, s_rx[3]);
    cester_assert_uint_eq(0x5a, s_rx[4]);
    for (i = 11; i < 35; i++) cester_assert_uint_eq(0xff, s_rx[i]);
    for (i = 0; i < 34; i++) cester_assert_true(s_ack[i] >= 0);
    cester_assert_int_eq(-1, s_ack[34]);
    reply = readPads(0, 0);
    cester_assert_int_eq(DIRECT, reply);
)

// 42h for slot A alone keeps the long reads going, whatever the empty slots
// are sent.
CESTER_TEST(read_command_for_slot_a_is_enough, multitap_blocks,
    int replies;
    replies = sequence(0x42, 0x42, 0x42, 0x42);
    cester_assert_int_eq(111, replies);
    replies = sequence(0x42, 0x00, 0x00, 0x00);
    cester_assert_int_eq(111, replies);
    replies = sequence(0x42, 0x01, 0x01, 0x01);
    cester_assert_int_eq(111, replies);
    replies = sequence(0x42, 0x43, 0x43, 0x43);
    cester_assert_int_eq(111, replies);
    replies = sequence(0x42, 0xff, 0xff, 0xff);
    cester_assert_int_eq(111, replies);
)

// Without it the read after the first long one is garbage, and so are the
// ones after that. 42h for the empty slots does not help.
CESTER_TEST(other_command_for_slot_a_ends_in_garbage, multitap_blocks,
    int replies;
    replies = sequence(0x00, 0x00, 0x00, 0x00);
    cester_assert_int_eq(122, replies);
    replies = sequence(0x00, 0x42, 0x42, 0x42);
    cester_assert_int_eq(122, replies);
    replies = sequence(0x00, 0x42, 0x00, 0x00);
    cester_assert_int_eq(122, replies);
    replies = sequence(0x00, 0x00, 0x42, 0x00);
    cester_assert_int_eq(122, replies);
    replies = sequence(0x00, 0x00, 0x00, 0x42);
    cester_assert_int_eq(122, replies);
    replies = sequence(0x01, 0x00, 0x00, 0x00);
    cester_assert_int_eq(122, replies);
    replies = sequence(0x43, 0x00, 0x00, 0x00);
    cester_assert_int_eq(122, replies);
    replies = sequence(0xff, 0x00, 0x00, 0x00);
    cester_assert_int_eq(122, replies);
)

// The card in slot A answers at 81h. Nothing answers at 80h.
CESTER_TEST(card_address, multitap_blocks,
    static const uint8_t normal[4] = {0x81, 0x52, 0x00, 0x00};
    static const uint8_t other[4] = {0x80, 0x52, 0x00, 0x00};
    readPads(0, 0);
    readPads(0, 0);
    sio0Frame(0, normal, 4, 40000);
    sio0Print("81h 52h", 0, 4);
    cester_assert_uint_eq(0x5a, s_rx[2]);
    cester_assert_uint_eq(0x5d, s_rx[3]);
    sio0Frame(0, other, 4, 40000);
    sio0Print("80h 52h", 0, 4);
    cester_assert_int_eq(-1, s_ack[0]);
    cester_assert_uint_eq(0xff, s_rx[1]);
)
