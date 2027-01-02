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

// Commands 40h and 4Fh of the DualShock 2: which arguments the pad takes, and
// what each bit of the reply mask adds to a controller read.
//
// Needs a DualShock 2 on port 2, with nobody touching it.

#include "tests/sio/sio0-frame.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
    #define PAD_PORT 1
    #define READ_LENGTH 21
    #define ALL_BITS 0x3ffff
    static int s_interruptsWereEnabled;
    static uint16_t s_t2Mode;
    static int s_isDualShock2;

    enum { DIGITAL = 0, ANALOG = 1 };

    static void pad(uint8_t command, uint8_t a, uint8_t b, uint8_t c, uint8_t d, uint8_t e, uint8_t f) {
        uint8_t out[9] = {0x01, command, 0x00, a, b, c, d, e, f};
        sio0Frame(PAD_PORT, out, 9, 8000);
        sio0Wait(SIO0_CYCLES_PER_MS / 2);
    }

    // A read with all the bytes the pad could have, sent on after the last /ACK.
    static void readAll(void) {
        static const uint8_t out[READ_LENGTH] = {0x01, 0x42};
        sio0Frame(PAD_PORT, out, READ_LENGTH, 8000);
        sio0Wait(SIO0_CYCLES_PER_MS / 2);
    }

    static void enter(void) { pad(0x43, 1, 0, 0, 0, 0, 0); }
    static void leave(void) { pad(0x43, 0, 0, 0, 0, 0, 0); }
    static void setMode(uint8_t mode) { pad(0x44, mode, 2, 0, 0, 0, 0); }

    // The bits of the 48 bit value of 4Fh: low has 0-31, high has 32-47.
    static void setMask(uint32_t low, uint32_t high) {
        pad(0x4f, low, low >> 8, low >> 16, low >> 24, high, high >> 8);
    }

    // Returns the value that was there.
    static int vref(uint8_t index, uint8_t value) {
        pad(0x40, index, value, 0, 0, 0, 0);
        return s_rx[5];
    }

    static int acked(int n) {
        int i = 0;
        while (i < n && s_ack[i] >= 0) i++;
        return i;
    }

    static int replyIs(uint8_t a, uint8_t b, uint8_t c, uint8_t d, uint8_t e, uint8_t f) {
        return s_rx[1] == 0xf3 && s_rx[2] == 0x5a && s_rx[3] == a && s_rx[4] == b && s_rx[5] == c && s_rx[6] == d &&
               s_rx[7] == e && s_rx[8] == f && acked(9) == 8;
    }

    // Digital mode, no motor mapped, normal mode: how the pad powers on. 44h
    // sets the mask of 4Fh back as well.
    static void restore(void) {
        int i;
        enter();
        setMode(ANALOG);
        for (i = 0; i < 12; i++) vref(i, 2);
        setMode(DIGITAL);
        pad(0x4d, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff);
        leave();
        sio0Wait(16 * SIO0_CYCLES_PER_MS);
    }

    static int s_lastByte;

    // Sets all 18 bits, then the mask, and returns the ID of the next read:
    // 79h if the pad kept the 18 bits.
    static int readWithMask(uint32_t low, uint32_t high) {
        enter();
        setMode(ANALOG);
        setMask(ALL_BITS, 0);
        setMask(low, high);
        ramsyscall_printf("4Fh %04x%08x ", high, low);
        sio0Print("reply", 1, 9);
        s_lastByte = s_rx[8];
        leave();
        readAll();
        sio0Print("    42h", 1, READ_LENGTH);
        return s_rx[1];
    }
)

CESTER_BEFORE_ALL(ds2_buttons,
    s_interruptsWereEnabled = enterCriticalSection();
    IMASK = 0;
    IREG = 0;
    s_t2Mode = SIO0_T2_MODE;
    SIO0_T2_MODE = 0;
    restore();
    enter();
    pad(0x45, 0, 0, 0, 0, 0, 0);
    sio0Print("45h", 1, 9);
    s_isDualShock2 = s_rx[1] == 0xf3 && s_rx[2] == 0x5a && s_rx[3] == 0x03;
    leave();
)

CESTER_AFTER_ALL(ds2_buttons,
    restore();
    readAll();
    sio0Print("42h at the end", 1, 9);
    SIO0_T2_MODE = s_t2Mode;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(pad_is_a_dualshock2, ds2_buttons,
    cester_assert_true(s_isDualShock2);
)

// 40h stores 00h to 03h. FFh reads the value and leaves it. 04h to FEh are
// refused: the value stays, and the last reply byte is FFh instead of 5Ah.
CESTER_TEST(vref_values, ds2_buttons,
    int index;
    int value;
    int i;
    enter();
    setMode(ANALOG);
    for (index = 0; index < 12; index++) cester_assert_int_eq(2, vref(index, 0xff));
    for (index = 0; index < 12; index++) {
        for (value = 0; value <= 0xff; value += index && value >= 8 && value < 0xf8 ? 8 : 1) {
            int stored = value < 4 ? value : 1;
            int last = value < 4 || value == 0xff ? 0x5a : 0xff;
            vref(index, 1);
            vref(index, value);
            if (index == 0 && (value < 6 || value > 0xfd)) {
                ramsyscall_printf("40h 00 %02x ", value);
                sio0Print("reply", 1, 9);
            }
            cester_assert_true(replyIs(0, 0, 1, 0, 0, last));
            vref(index, 0xff);
            cester_assert_true(replyIs(0, 0, stored, 0, 0, 0x5a));
            // The other eleven still have what they had.
            for (i = 0; i < 12 && value < 5; i++) {
                if (i != index) cester_assert_int_eq(2, vref(i, 0xff));
            }
        }
        vref(index, 2);
    }
    restore();
)

// All indexes above 0Bh.
CESTER_TEST(vref_index_limit, ds2_buttons,
    int index;
    int i;
    int different = 0;
    enter();
    setMode(ANALOG);
    for (i = 0; i < 12; i++) vref(i, i & 3);
    for (index = 0x0c; index <= 0xff; index++) {
        // Not even a read, and not the value one of the twelve has.
        for (i = 0; i < 2; i++) {
            vref(index, i ? ~index & 3 : 0xff);
            if (index == 0x0c || index == 0xff || !replyIs(0, 0, 0xff, 0, 0, 0xff)) {
                ramsyscall_printf("40h %02x ", index);
                sio0Print("reply", 1, 9);
            }
            if (!replyIs(0, 0, 0xff, 0, 0, 0xff)) different++;
        }
    }
    cester_assert_int_eq(0, different);
    // None of them reached one of the twelve values.
    for (i = 0; i < 12; i++) cester_assert_int_eq(i & 3, vref(i, 2));
    restore();
)

// The bits above the 18 known ones, one at a time, with bits 0-1. Bits 18-31
// make the pad refuse the whole value: it keeps the one it had, and the last
// reply byte is FFh. Bits 32-47 do nothing.
CESTER_TEST(mask_reserved_bits, ds2_buttons,
    int bit;
    cester_assert_uint_eq(0x71, readWithMask(0x00003, 0));
    cester_assert_uint_eq(0x79, readWithMask(ALL_BITS, 0));
    for (bit = 18; bit < 48; bit++) {
        cester_assert_uint_eq(bit < 32 ? 0x79 : 0x71,
                              readWithMask(0x00003 | (bit < 32 ? 1u << bit : 0), bit < 32 ? 0 : 1u << (bit - 32)));
        cester_assert_uint_eq(bit < 32 ? 0xff : 0x5a, s_lastByte);
    }
    cester_assert_uint_eq(0x71, readWithMask(0x00003, 0xffff));
    cester_assert_uint_eq(0x5a, s_lastByte);
    restore();
)

// One bit at a time, against the read with all of them. The buttons are FFh and
// their pressures 00h, so what tells the bits apart is the four sticks, which
// rest at different values.
CESTER_TEST(mask_single_bits, ds2_buttons,
    int bit;
    uint8_t all[READ_LENGTH];
    for (bit = 0; bit < 18; bit++) {
        int i;
        int id;
        cester_assert_uint_eq(0x79, readWithMask(ALL_BITS, 0));
        for (i = 0; i < READ_LENGTH; i++) all[i] = s_rx[i];
        id = readWithMask(1u << bit, 0);
        cester_assert_uint_eq(0x71, id);
        cester_assert_int_eq(4, acked(READ_LENGTH));
        // The sticks jitter by one.
        cester_assert_true(s_rx[3] - all[3 + bit] <= 1 && all[3 + bit] - s_rx[3] <= 1);
        cester_assert_uint_eq(0x00, s_rx[4]);
    }
    restore();
)

// The lowest n bits, for the length and the ID.
CESTER_TEST(mask_length, ds2_buttons,
    int n;
    for (n = 1; n <= 18; n++) {
        int halfwords = (n + 1) / 2;
        int id = readWithMask((1u << n) - 1, 0);
        cester_assert_uint_eq(0x70 | halfwords, id);
        cester_assert_int_eq(3 + 2 * halfwords - 1, acked(READ_LENGTH));
        if (n & 1) cester_assert_uint_eq(0x00, s_rx[3 + n]);
    }
    restore();
)

// A value without any of the 18 bits is refused as well.
CESTER_TEST(mask_empty, ds2_buttons,
    cester_assert_uint_eq(0x79, readWithMask(0, 0));
    cester_assert_uint_eq(0xff, s_lastByte);
    cester_assert_uint_eq(0x79, readWithMask(0, 0xffff));
    cester_assert_uint_eq(0xff, s_lastByte);
    restore();
    readAll();
    cester_assert_uint_eq(0x41, s_rx[1]);
)
