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

// Test 71h (19h,71h,index): reads one register of the CD-ROM decoder through
// the drive's controller. All 256 index values are read. No disc is needed,
// and nothing is written to the drive.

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
    static const uint8_t c_sub71 = 0x71;
    static int s_supported;
    static uint8_t s_cause[256];
    static uint8_t s_size[256];
    static uint8_t s_value[256];
    static uint8_t s_error[256];

    static void readRegister(int index) {
        uint8_t params[2];
        params[0] = c_sub71;
        params[1] = index;
        s_cdpResp[0] = s_cdpResp[1] = 0;
        s_cause[index] = cdpCommand(0x19, params, 2);
        s_size[index] = s_cdpRespSize;
        s_value[index] = s_cdpResp[0];
        s_error[index] = s_cdpResp[1];
    }

    static int s_versionCause;
    static int s_versionSize;
    static int s_answered;
    static int s_refused;

    // Asks for the controller version, then reads all registers once and prints them.
    static void readAll(void) {
        static const uint8_t sub20 = 0x20;
        s_versionCause = cdpCommand(0x19, &sub20, 1);
        s_versionSize = s_cdpRespSize;
        uint8_t version = s_cdpResp[3];
        ramsyscall_printf("DECREG controller %02x %02x %02x v%02x\n", s_cdpResp[0], s_cdpResp[1], s_cdpResp[2], version);
        s_supported = version != 0xc0;
        int silent = 0;
        for (int i = 0; (i < 256) && (silent < 3); i++) {
            readRegister(i);
            if ((s_cause[i] == 3) && (s_size[i] == 1)) s_answered++;
            if ((s_cause[i] == 5) && (s_size[i] == 2) && (s_error[i] == 0x10)) s_refused++;
            if (s_cause[i] == 0) silent++;
            if ((i & 15) == 0) ramsyscall_printf("DECREG %02x:", i);
            ramsyscall_printf(s_cause[i] == 3 ? " %02x" : " !%02x", s_cause[i] == 3 ? s_value[i] : s_error[i]);
            if ((i & 15) == 15) ramsyscall_printf("\n");
        }
        ramsyscall_printf("DECREG answered %d, error 10h %d, silent %d\n", s_answered, s_refused, silent);
    }
)

// The emulator skips every case that needs the registers.
CESTER_BEFORE_ALL(cd_decoder_regs,
    cdpBegin();
    if (!PCSX_TESTS) readAll();
)

CESTER_AFTER_ALL(cd_decoder_regs,
    cdpEnd();
)

// Controller version C0h has no subfunction 71h and answers with error 10h;
// every later one answers with an acknowledge and one byte.
CESTER_MAYBE_TEST(read_all, cd_decoder_regs,
    cester_assert_int_eq(3, s_versionCause);
    cester_assert_int_eq(4, s_versionSize);
    cester_assert_int_eq(s_supported ? 256 : 0, s_answered);
    cester_assert_int_eq(s_supported ? 0 : 256, s_refused);
)

// Only the low 5 bits of the index count, for 13h too. These are the registers
// whose value does not depend on the disc: 11h is the host interface status
// (no cause pending, both FIFOs empty, command taken), 12h the empty parameter
// FIFO, and 13h the command register, which holds the 19h being run. 02h and
// 04h read 0 most of the time, but not always with a disc turning. The
// registers that do not exist mostly read C0h but are not stable, with a disc
// in at least, so they are only counted.
CESTER_MAYBE_TEST(index_mirrors, cd_decoder_regs,
    if (s_supported) {
        static const uint8_t reg[4] = {0x08, 0x11, 0x12, 0x13};
        static const uint8_t expected[4] = {0x8a, 0xe0, 0x00, 0x19};
        int c0 = 0;
        int other = 0;
        for (int i = 0; i < 256; i++) {
            int r = i & 31;
            for (int k = 0; k < 4; k++) {
                if (r == reg[k]) cester_assert_uint_eq(expected[k], s_value[i]);
            }
            if ((r == 0x06) || (r == 0x09) || (r == 0x10) || (r > 0x14)) {
                if ((s_value[i] | 0x20) == 0xe0) {
                    c0++;
                } else {
                    other++;
                }
            }
        }
        ramsyscall_printf("DECREG registers that do not exist: C0h or E0h %d times, else %d\n", c0, other);
    } else {
        cester_assert_uint_eq(5, s_cause[0]);
    }
)

// Reading register 12h takes a byte out of the parameter FIFO, which is empty
// by then. The FIFO reports not empty afterwards, and the next command loses
// its first parameter: 19h,71h,28h runs as 19h,28h, an unknown subfunction.
// CLRPRM repairs it. Reading 11h does none of this.
CESTER_MAYBE_TEST(register_12_eats_a_parameter, cd_decoder_regs,
    if (s_supported) {
        static const uint8_t first[3] = {0x11, 0x12, 0x12};
        int cause[3];
        uint8_t empty[3];
        uint8_t resp[3][2];
        for (int i = 0; i < 3; i++) {
            cdpAck();
            cdpBank(0);
            CDP_REG(2) = 0x71;
            CDP_REG(2) = first[i];
            CDP_REG(1) = 0x19;
            cdpWaitCause(2000);
            while (CDP_REG(0) & 0x20) (void)CDP_REG(1);
            empty[i] = (CDP_REG(0) >> 3) & 1;
            CDP_REG(3) = (i == 2) ? 0x47 : 0x07;
            cdpDelay(1);
            static const uint8_t next[2] = {0x71, 0x28};
            s_cdpResp[0] = s_cdpResp[1] = 0;
            cause[i] = cdpCommand(0x19, next, 2);
            resp[i][0] = s_cdpResp[0];
            resp[i][1] = s_cdpResp[1];
            ramsyscall_printf("DECREG after %02x%s: empty %d, then 28h: cause %d, %02x %02x\n", first[i],
                              i == 2 ? " and CLRPRM" : "", empty[i], cause[i], resp[i][0], resp[i][1]);
        }
        cester_assert_int_eq(1, empty[0]);
        cester_assert_int_eq(3, cause[0]);
        cester_assert_uint_eq(0x8a, resp[0][0]);
        cester_assert_int_eq(0, empty[1]);
        cester_assert_int_eq(5, cause[1]);
        cester_assert_uint_eq(0x10, resp[1][1]);
        cester_assert_int_eq(3, cause[2]);
        cester_assert_uint_eq(0x8a, resp[2][0]);
    } else {
        cester_assert_uint_eq(5, s_cause[0x12]);
    }
)

CESTER_TEST(drive_still_answers, cd_decoder_regs,
    int answers = cdpAnswers();
    ramsyscall_printf("GetStat: size %d, %02x\n", s_cdpRespSize, s_cdpResp[0]);
    cester_assert_int_eq(1, answers);
)
