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

// What the drive's controller does with a command that is written while another
// one is still being taken, or still owes its second response, and what
// survives Init and Reset. The cases start with a Reset, so a drive without a
// disc can run them as well: for a short time after it the controller looks
// for a disc, and an Init sent then stays unfinished.

#include <stdint.h>

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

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
    enum { OV_NOP = 1, OV_READN = 6, OV_INIT = 10, OV_MUTE = 11, OV_DEMUTE = 12, OV_SETMODE = 14, OV_GETPARAM = 15, OV_TEST = 25, OV_RESET = 28 };

    static void ovDelayUs(uint32_t us) {
        uint16_t ticks = us * 17 / 4;
        uint16_t start = CDP_T2_VALUE;
        while ((uint16_t)(CDP_T2_VALUE - start) < ticks);
    }

    static void ovWrite(uint8_t command) {
        cdpBank(0);
        CDP_REG(1) = command;
    }

    // The cause within `ms`, 0 if none came. Its response goes to s_cdpResp.
    static int ovNext(int ms) {
        int cause = cdpWaitCause(ms);
        s_cdpRespSize = 0;
        while ((CDP_REG(0) & 0x20) && (s_cdpRespSize < 16)) s_cdpResp[s_cdpRespSize++] = CDP_REG(1);
        if (cause) cdpAck();
        return cause;
    }

    // Restarts the controller. It needs an eighth of a second to come back.
    static int ovReset(void) {
        int cause = cdpCommand(OV_RESET, 0, 0);
        cdpDelay(300);
        cdpAck();
        return cause;
    }

    static int ovReadMemory(uint16_t address) {
        uint8_t params[3];
        params[0] = 0x60;
        params[1] = address & 0xff;
        params[2] = address >> 8;
        int cause = cdpCommand(OV_TEST, params, 3);
        return ((cause == 3) && (s_cdpRespSize == 1)) ? s_cdpResp[0] : -1;
    }

    static int s_ovLidOpen;
    static uint8_t s_ovVersion;
)

CESTER_BEFORE_ALL(cd_command_overlap,
    static const uint8_t sub20 = 0x20;
    cdpBegin();
    cdpCommand(OV_TEST, &sub20, 1);
    s_ovVersion = s_cdpResp[3];
    cdpAnswers();
    cdpAnswers();
    s_ovLidOpen = (s_cdpResp[0] & 0x10) != 0;
    ramsyscall_printf("CDOVER controller v%02x lid %s\n", s_ovVersion, s_ovLidOpen ? "open" : "closed");
)

CESTER_AFTER_ALL(cd_command_overlap,
    ovReset();
    cdpEnd();
)

// A second Init is acknowledged while the first one is unfinished. With the
// lid open every Init finishes at once, so there each one gets both responses.
CESTER_MAYBE_TEST(second_init_is_acknowledged, cd_command_overlap,
    // ovNext looks once per millisecond, so 1 is the shortest gap that looks at all.
    static const int gaps[] = {1, 20, 100};
    for (int i = 0; i < 3; i++) {
        cester_assert_int_eq(3, ovReset());
        ovWrite(OV_INIT);
        int first = ovNext(50);
        int firstSize = s_cdpRespSize;
        int between = ovNext(s_ovLidOpen ? 50 : gaps[i]);
        ovWrite(OV_INIT);
        int second = ovNext(50);
        int secondSize = s_cdpRespSize;
        int after = ovNext(200);
        ramsyscall_printf("CDOVER Init twice, %d ms apart: %d, %d, %d, %d\n", gaps[i], first, between, second, after);
        cester_assert_int_eq(3, first);
        cester_assert_int_eq(1, firstSize);
        cester_assert_int_eq(3, second);
        cester_assert_int_eq(1, secondSize);
        // Nothing in between means that the first Init was still unfinished.
        cester_assert_int_eq(s_ovLidOpen ? 2 : 0, between);
        cester_assert_int_eq(s_ovLidOpen ? 2 : 0, after);
    }
)

// Init drops the busy flag well before its acknowledge. A command written in
// between is lost, although the flag said ready. Written after the
// acknowledge, the same command runs.
CESTER_MAYBE_TEST(init_loses_a_command_before_its_acknowledge, cd_command_overlap,
    int early = 0;
    int lost = 0;
    int control = 0;
    uint32_t shortest = 0xffff;
    uint32_t longest = 0;
    for (int i = 0; i < 8; i++) {
        cester_assert_int_eq(3, ovReset());
        ovWrite(OV_INIT);
        cdpBank(1);
        uint16_t start = CDP_T2_VALUE;
        while ((CDP_REG(0) & 0x80) && ((uint16_t)(CDP_T2_VALUE - start) < 40000));
        uint16_t ready = CDP_T2_VALUE;
        ovDelayUs(100);
        if ((CDP_REG(3) & 7) == 0) early++;
        ovWrite(OV_GETPARAM);
        cdpBank(1);
        while (((CDP_REG(3) & 7) == 0) && ((uint16_t)(CDP_T2_VALUE - ready) < 40000));
        uint32_t gap = (uint16_t)(CDP_T2_VALUE - ready) * 4 / 17;
        if (gap < shortest) shortest = gap;
        if (gap > longest) longest = gap;
        int first = ovNext(50);
        int firstSize = s_cdpRespSize;
        int second = ovNext(50);
        // On a lid-open console Init sends its second response here.
        if ((second == 2) && s_ovLidOpen) second = ovNext(50);
        if ((first == 3) && (firstSize == 1) && (second == 0)) lost++;
        ovWrite(OV_GETPARAM);
        if ((ovNext(50) == 3) && (s_cdpRespSize == 5)) control++;
    }
    ramsyscall_printf("CDOVER Init then GetParam at not busy: no cause yet %d, lost %d, control %d of 8, acknowledge %d to %d us after not busy\n", early, lost, control, shortest, longest);
    cester_assert_int_eq(8, early);
    cester_assert_int_eq(8, lost);
    cester_assert_int_eq(8, control);
)

// Nop answers with one byte, GetParam with five, so the answers tell which of
// the two ran. Written while the busy flag is set, exactly one of them does:
// the second replaces the first one until the controller has read it, and is
// thrown away after that. Written once the flag is clear, both run. The
// controller goes on answering in every case.
CESTER_MAYBE_TEST(busy_flag_decides, cd_command_overlap,
    int busyOnlyFirst = 0;
    int busyOnlySecond = 0;
    int readyBoth = 0;
    int other = 0;
    int answers = 0;
    int runs = 0;
    cester_assert_int_eq(3, ovReset());
    for (uint32_t delay = 0; delay <= 1500; delay += 50) {
        for (int i = 0; i < 6; i++) {
            ovDelayUs(500 + 137 * i);
            ovWrite(OV_NOP);
            cdpBank(0);
            if (delay) ovDelayUs(delay);
            int busy = CDP_REG(0) & 0x80;
            CDP_REG(1) = OV_GETPARAM;
            int first = ovNext(10);
            int firstSize = s_cdpRespSize;
            int second = ovNext(10);
            int secondSize = s_cdpRespSize;
            runs++;
            if (busy && (first == 3) && (firstSize == 1) && (second == 0)) busyOnlyFirst++;
            else if (busy && (first == 3) && (firstSize == 5) && (second == 0)) busyOnlySecond++;
            else if (!busy && (first == 3) && (firstSize == 1) && (second == 3) && (secondSize == 5)) readyBoth++;
            else other++;
            if (cdpAnswers()) answers++;
        }
    }
    ramsyscall_printf("CDOVER Nop then GetParam: busy, only Nop %d, only GetParam %d; ready, both %d; other %d\n", busyOnlyFirst, busyOnlySecond, readyBoth, other);
    cester_assert_int_gt(busyOnlyFirst, 0);
    cester_assert_int_gt(busyOnlySecond, 0);
    cester_assert_int_gt(readyBoth, 0);
    cester_assert_int_eq(0, other);
    cester_assert_int_eq(runs, answers);
)

// Until the controller has looked at the disc, ReadN fails with error 40h.
// The CD-DA bit of Setmode makes no difference.
CESTER_MAYBE_TEST(readn_before_disc_check, cd_command_overlap,
    for (int mode = 0; mode < 2; mode++) {
        uint8_t param = mode;
        cester_assert_int_eq(3, ovReset());
        int set = cdpCommand(OV_SETMODE, &param, 1);
        int back = cdpCommand(OV_GETPARAM, 0, 0);
        int modeRead = s_cdpResp[1];
        int cause = cdpCommand(OV_READN, 0, 0);
        ramsyscall_printf("CDOVER ReadN after Reset, mode %02x: cause %d, %02x %02x\n", modeRead, cause, s_cdpResp[0], s_cdpResp[1]);
        cester_assert_int_eq(3, set);
        cester_assert_int_eq(3, back);
        cester_assert_int_eq(mode, modeRead);
        cester_assert_int_eq(5, cause);
        cester_assert_int_eq(2, s_cdpRespSize);
        cester_assert_int_eq(s_ovLidOpen ? 0x80 : 0x40, s_cdpResp[1]);
    }
)

// Bit 1 of the controller's memory byte 40h is the mute state. Mute sets it,
// Init leaves it alone, Demute and Reset clear it. With the lid open the
// controller refuses Mute.
CESTER_MAYBE_TEST(mute_survives_init_not_reset, cd_command_overlap,
    cester_assert_int_eq(3, ovReset());
    int atReset = ovReadMemory(0x40);
    int muteCause = cdpCommand(OV_MUTE, 0, 0);
    int muted = ovReadMemory(0x40);
    int initCause = cdpCommand(OV_INIT, 0, 0);
    if (s_ovLidOpen) ovNext(50);
    int afterInit = ovReadMemory(0x40);
    int demuteCause = cdpCommand(OV_DEMUTE, 0, 0);
    int demuted = ovReadMemory(0x40);
    cdpCommand(OV_MUTE, 0, 0);
    int mutedAgain = ovReadMemory(0x40);
    cester_assert_int_eq(3, ovReset());
    int afterReset = ovReadMemory(0x40);
    ramsyscall_printf("CDOVER [40h]: reset %02x, mute %02x, Init %02x, Demute %02x, Mute %02x, Reset %02x\n", atReset, muted, afterInit, demuted, mutedAgain, afterReset);
    // A failed read gives -1, which has bit 1 set.
    cester_assert_int_ge(atReset, 0);
    cester_assert_int_ge(muted, 0);
    cester_assert_int_ge(afterInit, 0);
    cester_assert_int_ge(demuted, 0);
    cester_assert_int_ge(mutedAgain, 0);
    cester_assert_int_ge(afterReset, 0);
    cester_assert_int_eq(0, atReset & 2);
    cester_assert_int_eq(3, initCause);
    if (s_ovLidOpen) {
        cester_assert_int_eq(5, muteCause);
        cester_assert_int_eq(0, muted & 2);
        return;
    }
    cester_assert_int_eq(3, muteCause);
    cester_assert_int_eq(2, muted & 2);
    cester_assert_int_eq(2, afterInit & 2);
    cester_assert_int_eq(3, demuteCause);
    cester_assert_int_eq(0, demuted & 2);
    cester_assert_int_eq(2, mutedAgain & 2);
    cester_assert_int_eq(0, afterReset & 2);
)

// Test 75h puts its four bytes into the controller's memory at 1F0h and sends
// them from there.
CESTER_MAYBE_TEST(transfer_info_is_the_reply_buffer, cd_command_overlap,
    static const uint8_t sub75 = 0x75;
    cester_assert_int_eq(3, ovReset());
    int cause = cdpCommand(OV_TEST, &sub75, 1);
    int size = s_cdpRespSize;
    int info[4];
    int memory[4];
    for (int i = 0; i < 4; i++) info[i] = s_cdpResp[i];
    // Reading a byte leaves it at 1F0h, so that address comes first.
    for (int i = 0; i < 4; i++) memory[i] = ovReadMemory(0x1f0 + i);
    ramsyscall_printf("CDOVER 75h: %02x %02x %02x %02x, memory %02x %02x %02x %02x\n", info[0], info[1], info[2], info[3], memory[0], memory[1], memory[2], memory[3]);
    // Not known for vC0, so only the later versions are checked.
    if (s_ovVersion == 0xc0) return;
    cester_assert_int_eq(3, cause);
    cester_assert_int_eq(4, size);
    for (int i = 0; i < 4; i++) cester_assert_int_eq(info[i], memory[i]);
)

CESTER_TEST(drive_still_answers, cd_command_overlap,
    cester_assert_true(cdpAnswers());
)
