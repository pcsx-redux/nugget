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

// What running from ROM costs in two places of the retail kernel. A(2Ah) memcpy
// and A(28h) bzero are byte loops in uncached ROM, so their speed is that of
// the ROM, which COM_DELAY changes. And the kernel's DUART console, on a console
// that has no DUART, waits out a timeout for every character it prints.

#include <stdint.h>

#include "common/hardware/hwregs.h"
#include "common/syscalls/syscalls.h"
#include "rom-calls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

#define LOG(...) ramsyscall_printf(__VA_ARGS__)

#define BIOS_DELAY HW_U32(0xbf801010)
#define COM_DELAY HW_U32(0xbf801020)

// clang-format off

CESTER_BODY(
    static uint8_t s_src[2000];
    static uint8_t s_dst[2000];

    // Cycles, in steps of 8, with interrupts off.
    static uint32_t cyclesFor(int isMemcpy, uint32_t size, uint32_t comDelay) {
        enterCriticalSection();
        uint32_t oldMode = COUNTERS[2].mode;
        uint32_t oldDelay = COM_DELAY;
        COM_DELAY = comDelay;
        COUNTERS[2].mode = 0x200;
        COUNTERS[2].value = 0;
        if (isMemcpy) {
            syscall_memcpy(s_dst, s_src, size);
        } else {
            RS(bzero)(s_dst, size);
        }
        uint32_t t = COUNTERS[2].value & 0xffff;
        COM_DELAY = oldDelay;
        COUNTERS[2].mode = oldMode & 0x3ff;
        leaveCriticalSection();
        return t * 8;
    }

    static volatile uint32_t s_frames;
    static void onVblank(void) { s_frames++; }

    enum { DCB_WORDS = 0x320 / 4, FCB_WORDS = 0x2c0 / 4 };
    static uint32_t s_dcbs[DCB_WORDS];
    static uint32_t s_fcbs[FCB_WORDS];
    static volatile uint32_t *table(uint32_t pointer) { return (volatile uint32_t *)(HW_U32(pointer) | 0x80000000); }
)

// Per byte, from the difference between 1000 and 2000 bytes: the call itself
// drops out. COM_DELAY is set to both values that consoles were seen to start
// programs with, 00031125h and 0000132xh. With the second one the ROM is a
// quarter slower. The numbers are for the BIOS_DELAY that all of them had.
CESTER_TEST(memcpy_and_bzero_cycles, ti,
    static const uint32_t delays[2] = {0x00031125, 0x00001325};
    LOG("ROM BIOS_DELAY=%08x COM_DELAY=%08x\n", BIOS_DELAY, COM_DELAY);
    cester_assert_uint_eq(BIOS_DELAY, 0x0013243f);
    uint32_t tenths[2][2];
    for (int d = 0; d < 2; d++) {
        for (int m = 0; m < 2; m++) {
            for (int i = 0; i < 2000; i++) {
                s_src[i] = i * 7 + 1;
                s_dst[i] = 0xaa;
            }
            uint32_t c1 = cyclesFor(m, 1000, delays[d]);
            uint32_t c2 = cyclesFor(m, 2000, delays[d]);
            int bad = 0;
            for (int i = 0; i < 2000; i++) bad += s_dst[i] != (m ? s_src[i] : 0);
            tenths[d][m] = (c2 - c1) / 100;
            LOG("  COM_DELAY %08x %s: 1000 bytes %d, 2000 bytes %d cycles, %d.%d a byte, %d bytes wrong\n", delays[d], m ? "memcpy" : "bzero", c1, c2, tenths[d][m] / 10, tenths[d][m] % 10, bad);
            cester_assert_int_eq(0, bad);
        }
    }
    static const uint32_t expected[2][2] = {{1054, 1591}, {1321, 1991}};
    for (int d = 0; d < 2; d++) {
        for (int m = 0; m < 2; m++) {
            cester_assert_uint_ge(tenths[d][m], expected[d][m] - 4);
            cester_assert_uint_le(tenths[d][m], expected[d][m] + 4);
        }
    }
)

// Redirect 0 is the kernel's silent console, the control: no wait. Redirect 1
// is the DUART. The calls come back, but after seconds: measured on four models,
// 227 to 279 frames for the redirect and 214 to 522 for a character. With
// something at the DUART's address the case fails without the calls.
CESTER_TEST(duart_console_without_a_duart, ti,
    uint32_t event = syscall_openEvent(0xf2000003, 2, 0x1000, onVblank);
    syscall_enableEvent(event);
    syscall_enableTimerIRQ(3);
    int status = HW_U8(0xbf802021);
    volatile uint32_t *dcbs = table(0x80000150);
    volatile uint32_t *fcbs = table(0x80000140);
    LOG("ROM DUART status register reads %02x, KernelRedirect 0 and 1, one character each\n", status);
    // The console in use may be a loader's own. Nothing can be printed until
    // its device and handles are back.
    for (int i = 0; i < DCB_WORDS; i++) s_dcbs[i] = dcbs[i];
    for (int i = 0; i < FCB_WORDS; i++) s_fcbs[i] = fcbs[i];
    uint32_t mask = IMASK;
    uint32_t t[5] = {0};
    int tty[2] = {-1, -1};
    for (int mode = 0; mode < 2 && status == 0xff; mode++) {
        t[mode * 2] = s_frames;
        RS(kernelRedirect)(mode);
        t[mode * 2 + 1] = s_frames;
        tty[mode] = RS(isatty)(1);
        RS(putchar)('A');
        t[mode * 2 + 2] = s_frames;
    }
    enterCriticalSection();
    for (int i = 0; i < DCB_WORDS; i++) dcbs[i] = s_dcbs[i];
    for (int i = 0; i < FCB_WORDS; i++) fcbs[i] = s_fcbs[i];
    IMASK = mask;
    leaveCriticalSection();
    syscall_closeEvent(event);
    LOG("  silent console: isatty %d, redirect %d frames, character %d. DUART: isatty %d, redirect %d frames, character %d\n", tty[0], t[1] - t[0], t[2] - t[1], tty[1], t[3] - t[2], t[4] - t[3]);
    cester_assert_int_eq(0xff, status);
    cester_assert_int_eq(0, tty[0]);
    cester_assert_int_eq(1, tty[1]);
    cester_assert_uint_le(t[2] - t[0], 1);
    cester_assert_uint_gt(t[3] - t[2], 180);
    cester_assert_uint_gt(t[4] - t[3], 180);
)
