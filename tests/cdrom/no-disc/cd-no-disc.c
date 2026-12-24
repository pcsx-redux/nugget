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

// What the drive answers when it has no disc to work with: nothing in it, or
// the lid open. It needs a drive like that; with a disc in it, every case says
// so and checks nothing. RESULTS.md has the whole table.

#include <stdint.h>

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "common/hardware/cdrom.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

#include "cester-cdports.c"

CESTER_BODY(
    struct NdCommand {
        const char *name;
        uint8_t command;
        uint8_t count;
        uint8_t params[3];
    };

    static uint8_t s_ndStat;
    static int s_ndUsable;

    static int ndStat(void) { return cdpCommand(CDL_NOP, 0, 0) == 3 ? s_cdpResp[0] : -1; }

    // The next cause within `ms`, 0 if none came. Its response goes to s_cdpResp.
    static int ndNext(int ms) {
        int cause = cdpWaitCause(ms);
        s_cdpRespSize = 0;
        while ((CDP_REG(0) & 0x20) && (s_cdpRespSize < 16)) s_cdpResp[s_cdpRespSize++] = CDP_REG(1);
        if (cause) cdpAck();
        return cause;
    }

    static int ndUsable(void) {
        if (!s_ndUsable) ramsyscall_printf("CDNODISC there is a disc: not checked\n");
        return s_ndUsable;
    }

    // Each of these gets both responses, the second one at once.
    static void ndCompletes(int command) {
        int cause = cdpCommand(command, 0, 0);
        cester_assert_int_eq(3, cause);
        cester_assert_int_eq(1, s_cdpRespSize);
        cester_assert_uint_eq(s_ndStat, s_cdpResp[0]);
        cause = ndNext(100);
        cester_assert_int_eq(2, cause);
        cester_assert_int_eq(1, s_cdpRespSize);
        cester_assert_uint_eq(s_ndStat, s_cdpResp[0]);
        int stat = ndStat();
        cester_assert_int_eq(s_ndStat, stat);
    }
)

// After power-on or a Reset with the lid closed the drive looks for a disc
// first, for a few seconds.
CESTER_BEFORE_ALL(cd_no_disc,
    cdpBegin();
    int stat = -1;
    for (int i = 0; i < 400; i++) {
        stat = ndStat();
        // The motor can be off for a part of the search.
        if ((i >= 60) && (stat >= 0) && ((stat & 0xe2) == 0)) break;
        cdpDelay(100);
    }
    s_ndStat = stat;
    if ((stat < 0) || (stat & 0x10)) {
        // A drive that does not answer fails the cases.
        s_ndUsable = 1;
    } else if ((stat & 0xe2) == 0) {
        // A stopped drive with a disc answers GetID with the disc's.
        int cause = cdpCommand(CDL_GETID, 0, 0);
        if (cause == 3) cause = ndNext(10000);
        s_ndUsable = (cause == 5) && (s_cdpResp[1] == 0x40);
    }
    ramsyscall_printf("CDNODISC stat %02x, lid %s\n", s_ndStat, s_ndStat & 0x10 ? "open" : "closed");
)

CESTER_AFTER_ALL(cd_no_disc,
    cdpEnd();
)

// The refusal comes before the parameters are looked at: a Setloc or a GetTD
// with a value that is not BCD, and a SetSession 0, get it as well.
CESTER_MAYBE_TEST(disc_commands_are_refused, cd_no_disc,
    static const struct NdCommand commands[] = {
        {"Setloc", CDL_SETLOC, 3, {0, 2, 0}}, {"Setloc 60h seconds", CDL_SETLOC, 3, {0, 0x60, 0}},
        {"Play", CDL_PLAY, 0, {0}}, {"Play track 1", CDL_PLAY, 1, {1}}, {"Forward", CDL_FORWARD, 0, {0}},
        {"Backward", CDL_BACKWARD, 0, {0}}, {"ReadN", CDL_READN, 0, {0}}, {"MotorOn", CDL_STANDBY, 0, {0}},
        {"Stop", CDL_STOP, 0, {0}}, {"Pause", CDL_PAUSE, 0, {0}}, {"Mute", CDL_MUTE, 0, {0}},
        {"Demute", CDL_DEMUTE, 0, {0}}, {"Setfilter", CDL_SETFILTER, 2, {0, 0}}, {"GetlocL", CDL_GETLOCL, 0, {0}},
        {"GetlocP", CDL_GETLOCP, 0, {0}}, {"SetSession 1", CDL_READT, 1, {1}}, {"SetSession 0", CDL_READT, 1, {0}},
        {"GetTN", CDL_GETTN, 0, {0}}, {"GetTD 0", CDL_GETTD, 1, {0}}, {"GetTD 1Ah", CDL_GETTD, 1, {0x1a}},
        {"SeekL", CDL_SEEKL, 0, {0}}, {"SeekP", CDL_SEEKP, 0, {0}}, {"ReadS", CDL_READS, 0, {0}},
        {"GetQ", CDL_GETQ, 2, {1, 0}},
    };
    if (!ndUsable()) return;
    for (unsigned i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
        const struct NdCommand *c = &commands[i];
        int cause = cdpCommand(c->command, c->params, c->count);
        if ((cause != 5) || (s_cdpRespSize != 2) || (s_cdpResp[0] != (s_ndStat | 1)) || (s_cdpResp[1] != 0x80)) {
            ramsyscall_printf("CDNODISC %s: cause %d, %d bytes, %02x %02x\n", c->name, cause, s_cdpRespSize, s_cdpResp[0], s_cdpResp[1]);
        }
        cester_assert_int_eq(5, cause);
        cester_assert_int_eq(2, s_cdpRespSize);
        cester_assert_uint_eq(s_ndStat | 1, s_cdpResp[0]);
        cester_assert_uint_eq(0x80, s_cdpResp[1]);
        int more = ndNext(20);
        cester_assert_int_eq(0, more);
        int stat = ndStat();
        cester_assert_int_eq(s_ndStat, stat);
    }
)

// A wrong number of parameters and an unknown opcode are noticed before that.
CESTER_MAYBE_TEST(wrong_commands_get_their_usual_error, cd_no_disc,
    static const struct NdCommand commands[] = {
        {"Setloc, 1 parameter", CDL_SETLOC, 1, {0}}, {"GetTD, none", CDL_GETTD, 0, {0}},
        {"Mute, 1 parameter", CDL_MUTE, 1, {0}}, {"SeekL, 1 parameter", CDL_SEEKL, 1, {0}},
        {"GetID, 1 parameter", CDL_GETID, 1, {0}}, {"00h", 0x00, 0, {0}}, {"17h", 0x17, 0, {0}}, {"20h", 0x20, 0, {0}},
    };
    if (!ndUsable()) return;
    for (unsigned i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
        const struct NdCommand *c = &commands[i];
        int cause = cdpCommand(c->command, c->params, c->count);
        cester_assert_int_eq(5, cause);
        cester_assert_int_eq(2, s_cdpRespSize);
        cester_assert_uint_eq(s_ndStat | 1, s_cdpResp[0]);
        cester_assert_uint_eq(i < 5 ? 0x20 : 0x40, s_cdpResp[1]);
    }
)

CESTER_MAYBE_TEST(setmode_and_getparam_work, cd_no_disc,
    static const uint8_t mode = 0x20;
    static const uint8_t none = 0;
    if (!ndUsable()) return;
    int cause = cdpCommand(CDL_SETMODE, &mode, 1);
    cester_assert_int_eq(3, cause);
    cester_assert_int_eq(1, s_cdpRespSize);
    cester_assert_uint_eq(s_ndStat, s_cdpResp[0]);
    cause = cdpCommand(CDL_GETMODE, 0, 0);
    cester_assert_int_eq(3, cause);
    cester_assert_int_eq(5, s_cdpRespSize);
    cester_assert_uint_eq(s_ndStat, s_cdpResp[0]);
    cester_assert_uint_eq(0x20, s_cdpResp[1]);
    cause = cdpCommand(CDL_SETMODE, &none, 1);
    cester_assert_int_eq(3, cause);
)

CESTER_MAYBE_TEST(init_completes_at_once, cd_no_disc,
    if (!ndUsable()) return;
    ndCompletes(CDL_INIT);
)

CESTER_MAYBE_TEST(readtoc_completes_at_once, cd_no_disc,
    if (!ndUsable()) return;
    ndCompletes(CDL_READTOC);
)

CESTER_MAYBE_TEST(getid, cd_no_disc,
    if (!ndUsable()) return;
    int cause = cdpCommand(CDL_GETID, 0, 0);
    if (s_ndStat & 0x10) {
        cester_assert_int_eq(5, cause);
        cester_assert_int_eq(2, s_cdpRespSize);
        cester_assert_uint_eq(0x11, s_cdpResp[0]);
        cester_assert_uint_eq(0x80, s_cdpResp[1]);
        return;
    }
    cester_assert_int_eq(3, cause);
    cester_assert_uint_eq(0x00, s_cdpResp[0]);
    cause = ndNext(1000);
    cester_assert_int_eq(5, cause);
    cester_assert_int_eq(8, s_cdpRespSize);
    cester_assert_uint_eq(0x08, s_cdpResp[0]);
    cester_assert_uint_eq(0x40, s_cdpResp[1]);
    cester_assert_uint_eq(0x00, s_cdpResp[2]);
    cester_assert_uint_eq(0x00, s_cdpResp[3]);
)
