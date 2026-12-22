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
)

CESTER_BEFORE_ALL(cd_decoder_regs,
    cdpBegin();
)

CESTER_AFTER_ALL(cd_decoder_regs,
    cdpEnd();
)

// Reads all of them once and prints them. Controller version C0h has no
// subfunction 71h and answers with error 10h; every later one answers with an
// acknowledge and one byte.
CESTER_MAYBE_TEST(read_all, cd_decoder_regs,
    static const uint8_t sub20 = 0x20;
    int cause = cdpCommand(0x19, &sub20, 1);
    uint8_t version = s_cdpResp[3];
    ramsyscall_printf("DECREG controller %02x %02x %02x v%02x\n", s_cdpResp[0], s_cdpResp[1], s_cdpResp[2], version);
    cester_assert_int_eq(3, cause);
    cester_assert_int_eq(4, s_cdpRespSize);
    s_supported = version != 0xc0;
    int answered = 0;
    int refused = 0;
    int silent = 0;
    for (int i = 0; (i < 256) && (silent < 3); i++) {
        readRegister(i);
        if ((s_cause[i] == 3) && (s_size[i] == 1)) answered++;
        if ((s_cause[i] == 5) && (s_size[i] == 2) && (s_error[i] == 0x10)) refused++;
        if (s_cause[i] == 0) silent++;
        if ((i & 15) == 0) ramsyscall_printf("DECREG %02x:", i);
        ramsyscall_printf(s_cause[i] == 3 ? " %02x" : " !%02x", s_cause[i] == 3 ? s_value[i] : s_error[i]);
        if ((i & 15) == 15) ramsyscall_printf("\n");
    }
    ramsyscall_printf("DECREG answered %d, error 10h %d, silent %d\n", answered, refused, silent);
    cester_assert_int_eq(s_supported ? 256 : 0, answered);
    cester_assert_int_eq(s_supported ? 0 : 256, refused);
)

// Only the low 5 bits of the index count, for 13h too.
CESTER_MAYBE_TEST(index_mirrors, cd_decoder_regs,
    if (s_supported) {
        int differ = 0;
        for (int i = 32; i < 256; i++) {
            // 0Ch to 0Fh are address counters, free to move with a disc in.
            if (((i & 31) >= 0x0c) && ((i & 31) <= 0x0f)) continue;
            if (s_value[i] != s_value[i & 31]) {
                differ++;
                ramsyscall_printf("DECREG index %02x reads %02x, %02x reads %02x\n", i, s_value[i], i & 31,
                                  s_value[i & 31]);
            }
        }
        cester_assert_int_eq(0, differ);
        // The mirrors are of registers that do not all read the same.
        cester_assert_uint_ne(s_value[0x02], s_value[0x06]);
        cester_assert_uint_ne(s_value[0x08], s_value[0x11]);
    } else {
        cester_assert_uint_eq(5, s_cause[0]);
    }
)

// The registers that do not depend on the disc. 11h is the host interface
// status: no cause pending, both FIFOs empty, command taken. 13h is the
// command register and returns the command being run, 19h.
CESTER_MAYBE_TEST(fixed_values, cd_decoder_regs,
    if (s_supported) {
        cester_assert_uint_eq(0x00, s_value[0x02]);
        // Bit 5 of 06h differs between consoles.
        cester_assert_uint_eq(0xe0, s_value[0x06] | 0x20);
        cester_assert_uint_eq(0x8a, s_value[0x08]);
        cester_assert_uint_eq(0xc0, s_value[0x09]);
        cester_assert_uint_eq(0xc0, s_value[0x10]);
        cester_assert_uint_eq(0xe0, s_value[0x11]);
        cester_assert_uint_eq(0x19, s_value[0x13]);
        cester_assert_uint_eq(0xff, s_value[0x14]);
        for (int i = 0x15; i < 0x20; i++) cester_assert_uint_eq(0xc0, s_value[i]);
    } else {
        cester_assert_uint_eq(5, s_cause[0x13]);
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
