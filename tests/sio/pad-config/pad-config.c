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

// Configuration mode of the DualShock family: command 42h in configuration
// mode, the arguments of 43h and 44h, the actuator map of 4Dh, and the
// watchdog that takes the pad back to digital mode.
//
// Measured on an SCPH-110 and on a DualShock 2, so the test looks at the pad
// first:
//   - type 03h from command 45h is taken for a DualShock 2
//   - type 01h is taken for an SCPH-110 if 44h with mode 02h returns an error
//     byte of FFh. The SCPH-1200 has type 01h too, and is said to return 00h.
// On any other pad only the read in configuration mode is checked, and the
// other cases say that they are not.
//
// Needs one of those pads on port PAD_PORT, with nobody touching it. No frame
// sends a value to a motor.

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

#ifndef PAD_PORT
#define PAD_PORT 0
#endif

CESTER_BODY(
    static int s_interruptsWereEnabled;
    static uint16_t s_t2Mode;
    enum { UNKNOWN, SCPH_110, DUALSHOCK_2 };
    static const char *const s_padNames[] = {"unknown", "SCPH-110", "DualShock 2"};
    static int s_pad;
    static int s_answers;

    #define SKIP_UNKNOWN_PAD                                          \
        if (s_pad == UNKNOWN) {                                       \
            ramsyscall_printf("NOT CHECKED: the pad is unknown\n");   \
            return;                                                   \
        }

    enum { DIGITAL = 0, ANALOG = 1 };

    static void pad(uint8_t command, uint8_t a, uint8_t b, uint8_t c, uint8_t d, uint8_t e, uint8_t f) {
        uint8_t out[9] = {0x01, command, 0x00, a, b, c, d, e, f};
        sio0Frame(PAD_PORT, out, 9, 8000);
        sio0Wait(SIO0_CYCLES_PER_MS / 2);
    }

    static void poll(void) { pad(0x42, 0, 0, 0, 0, 0, 0); }
    static void enter(void) { pad(0x43, 1, 0, 0, 0, 0, 0); }
    static void leave(void) { pad(0x43, 0, 0, 0, 0, 0, 0); }
    static void setMode(uint8_t mode) { pad(0x44, mode, 2, 0, 0, 0, 0); }
    static void query(void) { pad(0x45, 0, 0, 0, 0, 0, 0); }
    static void unmap(void) { pad(0x4d, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff); }
    static void mapMotors(void) { pad(0x4d, 0x00, 0x01, 0xff, 0xff, 0xff, 0xff); }

    // Bytes acknowledged from the start of the last frame.
    static int acked(void) {
        int n = 0;
        while (n < 9 && s_ack[n] >= 0) n++;
        return n;
    }

    // Digital mode, no motor mapped, normal mode: how the pad powers on.
    static void restore(void) {
        enter();
        setMode(DIGITAL);
        unmap();
        leave();
        sio0Wait(16 * SIO0_CYCLES_PER_MS);
    }

    struct Survival {
        int id;
        int mode;
        int map0;
        int map1;
    };

    // Analog mode with both motors mapped.
    static void arm(int leaveConfig) {
        enter();
        setMode(ANALOG);
        mapMotors();
        if (leaveConfig) leave();
    }

    static struct Survival survival(const char *what, int ms) {
        struct Survival r;
        poll();
        r.id = s_rx[1];
        enter();
        query();
        r.mode = s_rx[5];
        unmap();
        r.map0 = s_rx[3];
        r.map1 = s_rx[4];
        ramsyscall_printf("%s %d ms: id %02x mode %d map %02x %02x\n", what, ms, r.id, r.mode, r.map0, r.map1);
        restore();
        return r;
    }

    static struct Survival afterSilence(int leaveConfig, int ms) {
        arm(leaveConfig);
        sio0Wait(ms * SIO0_CYCLES_PER_MS);
        return survival(leaveConfig ? "silent" : "silent in configuration mode", ms);
    }

    static int near(int a, int b) { return a - b < 24 && b - a < 24; }
)

CESTER_BEFORE_ALL(pad_config,
    s_interruptsWereEnabled = enterCriticalSection();
    IMASK = 0;
    IREG = 0;
    s_t2Mode = SIO0_T2_MODE;
    SIO0_T2_MODE = 0;
    restore();
    enter();
    query();
    sio0Print("45h", 1, 9);
    s_answers = s_rx[1] == 0xf3 && s_rx[2] == 0x5a;
    if (s_answers && s_rx[3] == 0x03) {
        s_pad = DUALSHOCK_2;
    } else if (s_answers && s_rx[3] == 0x01) {
        setMode(0x02);
        sio0Print("44h 02", 1, 9);
        if (s_rx[5] == 0xff) s_pad = SCPH_110;
    }
    leave();
    ramsyscall_printf("pad: %s\n", s_padNames[s_pad]);
)

CESTER_AFTER_ALL(pad_config,
    restore();
    SIO0_T2_MODE = s_t2Mode;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(pad_has_configuration_mode, pad_config,
    cester_assert_true(s_answers);
)

// 42h in configuration mode has the full nine bytes and the sticks, although
// the pad is in digital mode: a digital frame ends after five bytes.
CESTER_TEST(config_read_has_sticks_in_digital_mode, pad_config,
    int i;
    uint8_t sticks[4];
    poll();
    sio0Print("42h digital", 1, 9);
    cester_assert_uint_eq(0x41, s_rx[1]);
    cester_assert_int_eq(4, acked());
    enter();
    query();
    cester_assert_uint_eq(DIGITAL, s_rx[5]);
    poll();
    sio0Print("42h digital, configuration mode", 1, 9);
    cester_assert_uint_eq(0xf3, s_rx[1]);
    cester_assert_uint_eq(0x5a, s_rx[2]);
    cester_assert_uint_eq(0xff, s_rx[3]);
    cester_assert_uint_eq(0xff, s_rx[4]);
    cester_assert_int_eq(8, acked());
    for (i = 0; i < 4; i++) sticks[i] = s_rx[5 + i];
    setMode(ANALOG);
    leave();
    poll();
    sio0Print("42h analog", 1, 9);
    cester_assert_uint_eq(0x73, s_rx[1]);
    for (i = 0; i < 4; i++) {
        // Near the middle, so FFh or 00h filling would not pass.
        cester_assert_true(s_rx[5 + i] > 0x40 && s_rx[5 + i] < 0xc0);
        cester_assert_true(near(sticks[i], s_rx[5 + i]));
    }
    restore();
)

// Only 01h enters configuration mode and only 00h leaves it.
CESTER_MAYBE_TEST(enter_argument, pad_config,
    static const uint8_t others[] = {0x02, 0xff};
    unsigned i;
    SKIP_UNKNOWN_PAD
    for (i = 0; i < 2; i++) {
        pad(0x43, others[i], 0, 0, 0, 0, 0);
        query();
        ramsyscall_printf("43h %02x in normal mode, ", others[i]);
        sio0Print("45h", 1, 9);
        cester_assert_uint_eq(0x41, s_rx[1]);
        cester_assert_int_eq(1, acked());
        enter();
        pad(0x43, others[i], 0, 0, 0, 0, 0);
        query();
        ramsyscall_printf("43h %02x in configuration mode, ", others[i]);
        sio0Print("45h", 1, 9);
        cester_assert_uint_eq(0xf3, s_rx[1]);
        leave();
    }
    enter();
    enter();
    cester_assert_uint_eq(0xf3, s_rx[1]);
    query();
    cester_assert_uint_eq(0xf3, s_rx[1]);
    leave();
    poll();
    cester_assert_uint_eq(0x41, s_rx[1]);
)

// 44h with a mode above 01h changes nothing and returns FFh in reply byte 5,
// on both models. Mode 02h told the SCPH-110 apart, so it is not in the list.
CESTER_MAYBE_TEST(bad_mode_is_refused, pad_config,
    static const uint8_t bad[] = {0x03, 0x80, 0x81, 0xff};
    int mode;
    unsigned i;
    SKIP_UNKNOWN_PAD
    enter();
    for (mode = ANALOG; mode >= DIGITAL; mode--) {
        setMode(mode);
        cester_assert_uint_eq(0x00, s_rx[5]);
        for (i = 0; i < sizeof(bad); i++) {
            setMode(bad[i]);
            ramsyscall_printf("mode %d, 44h %02x, ", mode, bad[i]);
            sio0Print("reply", 1, 9);
            cester_assert_uint_eq(0xf3, s_rx[1]);
            cester_assert_uint_eq(0xff, s_rx[5]);
            query();
            cester_assert_uint_eq(0xf3, s_rx[1]);
            cester_assert_uint_eq(mode, s_rx[5]);
        }
    }
    restore();
)

// 44h unmaps the actuators, whatever the mode, also for a mode it refuses.
// Leaving and entering configuration mode does not.
CESTER_MAYBE_TEST(set_mode_unmaps_actuators, pad_config,
    static const uint8_t modes[] = {0x00, 0x01, 0x01, 0x00, 0x02, 0xff};
    unsigned i;
    int n;
    SKIP_UNKNOWN_PAD
    enter();
    mapMotors();
    leave();
    enter();
    unmap();
    sio0Print("4Dh after 43h 00, 43h 01", 1, 9);
    cester_assert_uint_eq(0x00, s_rx[3]);
    cester_assert_uint_eq(0x01, s_rx[4]);
    for (i = 0; i < sizeof(modes); i++) {
        mapMotors();
        setMode(modes[i]);
        unmap();
        ramsyscall_printf("4Dh after 44h %02x, ", modes[i]);
        sio0Print("reply", 1, 9);
        cester_assert_uint_eq(0xf3, s_rx[1]);
        for (n = 3; n < 9; n++) cester_assert_uint_eq(0xff, s_rx[n]);
    }
    restore();
)

// An actuator mapped to the third or fourth byte makes a digital frame one
// halfword longer, one mapped to the fifth or sixth two, and the ID counts
// the halfwords. The extra reply bytes are zero. An actuator the pad does not
// have changes nothing, and an analog frame is long enough already.
CESTER_MAYBE_TEST(actuator_map_sets_frame_length, pad_config,
    static const uint8_t ids[] = {0x41, 0x41, 0x42, 0x42, 0x43, 0x43};
    int mode;
    int actuator;
    int slot;
    int n;
    SKIP_UNKNOWN_PAD
    for (mode = DIGITAL; mode <= ANALOG; mode++) {
        for (actuator = 0; actuator < 3; actuator++) {
            for (slot = 0; slot < 6; slot++) {
                uint8_t map[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
                int id = mode == ANALOG ? 0x73 : actuator == 2 ? 0x41 : ids[slot];
                int length = 3 + 2 * (id & 0x0f);
                map[slot] = actuator;
                enter();
                setMode(mode);
                pad(0x4d, map[0], map[1], map[2], map[3], map[4], map[5]);
                leave();
                poll();
                ramsyscall_printf("mode %d, actuator %d on byte %d, ", mode, actuator, slot);
                sio0Print("42h", 1, 9);
                cester_assert_uint_eq(id, s_rx[1]);
                cester_assert_uint_eq(0x5a, s_rx[2]);
                cester_assert_int_eq(length - 1, acked());
                if (mode == DIGITAL) {
                    for (n = 5; n < length; n++) cester_assert_uint_eq(0x00, s_rx[n]);
                }
            }
        }
    }
    restore();
)

// Once configuration mode was entered, a pad that is left alone for too long
// goes back to digital mode with no actuator mapped. Two seconds are fine on
// both models and three and a half are too long on both.
CESTER_MAYBE_TEST(watchdog_resets_the_pad, pad_config,
    SKIP_UNKNOWN_PAD
    struct Survival r = afterSilence(1, 2000);
    cester_assert_uint_eq(0x73, r.id);
    cester_assert_int_eq(ANALOG, r.mode);
    cester_assert_uint_eq(0x00, r.map0);
    cester_assert_uint_eq(0x01, r.map1);
    r = afterSilence(1, 3500);
    cester_assert_uint_eq(0x41, r.id);
    cester_assert_int_eq(DIGITAL, r.mode);
    cester_assert_uint_eq(0xff, r.map0);
    cester_assert_uint_eq(0xff, r.map1);
)

// The DualShock 2 gives up after 2.5 seconds, the SCPH-110 after 3.
CESTER_MAYBE_TEST(watchdog_time_by_model, pad_config,
    SKIP_UNKNOWN_PAD
    struct Survival r = afterSilence(1, s_pad == DUALSHOCK_2 ? 2400 : 2800);
    cester_assert_uint_eq(0x73, r.id);
    cester_assert_uint_eq(0x00, r.map0);
    r = afterSilence(1, s_pad == DUALSHOCK_2 ? 2650 : 3150);
    cester_assert_uint_eq(0x41, r.id);
    cester_assert_uint_eq(0xff, r.map0);
)

// The same without leaving configuration mode, which the reset ends too.
CESTER_MAYBE_TEST(watchdog_ends_configuration_mode, pad_config,
    SKIP_UNKNOWN_PAD
    struct Survival r = afterSilence(0, 2000);
    cester_assert_uint_eq(0xf3, r.id);
    cester_assert_uint_eq(0x00, r.map0);
    r = afterSilence(0, 3500);
    cester_assert_uint_eq(0x41, r.id);
    cester_assert_uint_eq(0xff, r.map0);
)

// Selecting the port is enough to keep the pad, no byte has to be sent.
// Traffic on the other port does not help.
CESTER_MAYBE_TEST(select_feeds_the_watchdog, pad_config,
    static const uint8_t out[] = {0x01, 0x42, 0x00, 0x00, 0x00};
    int i;
    struct Survival r;
    SKIP_UNKNOWN_PAD
    arm(1);
    for (i = 0; i < 40; i++) {
        sio0Wait(100 * SIO0_CYCLES_PER_MS);
        sio0Select(PAD_PORT);
        sio0Deselect();
    }
    r = survival("selected only, for", 4000);
    cester_assert_uint_eq(0x73, r.id);
    cester_assert_uint_eq(0x00, r.map0);
    arm(1);
    for (i = 0; i < 40; i++) {
        sio0Wait(100 * SIO0_CYCLES_PER_MS);
        sio0Frame(!PAD_PORT, out, 5, 8000);
    }
    r = survival("other port polled, for", 4000);
    cester_assert_uint_eq(0x41, r.id);
    cester_assert_uint_eq(0xff, r.map0);
)
