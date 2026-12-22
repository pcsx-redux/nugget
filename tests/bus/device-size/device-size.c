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

/* The size field of the Delay/Size registers, bits 16-20. For the SPU (DEV4)
 * and the CD-ROM (DEV5) it does nothing: every register stays reachable with
 * every size. On DEV0 an access past the size is a bus error.
 */

CESTER_BODY(
    void installExceptionHandlers(uint32_t (*handler)(uint32_t * regs, uint32_t from));
    void uninstallExceptionHandlers();

#define R32(a) (*(volatile uint32_t *)(a))
#define R16(a) (*(volatile uint16_t *)(a))
#define R8(a) (*(volatile uint8_t *)(a))
#define DEV0 0xbf801008
#define DEV4 0xbf801014
#define DEV5 0xbf801018

    static volatile unsigned s_errors;
    static volatile uint32_t s_code;
    static uint32_t handler(uint32_t * regs, uint32_t from) {
        uint32_t cause;
        uint32_t epc;
        __asm__ volatile("mfc0 %0, $13\nnop\nmfc0 %1, $14\nnop" : "=&r"(cause), "=&r"(epc));
        s_errors++;
        s_code = (cause >> 2) & 31;
        return epc + 4;
    }
    static uint32_t withSize(uint32_t old, unsigned size) { return (old & ~0x1f0000) | (size << 16); }

    // How many bus errors a halfword load gives. The nops keep the exception
    // from landing in later code.
    static unsigned loadErrors(uint32_t address) {
        unsigned before = s_errors;
        uint32_t value;
        __asm__ volatile(".set push\n.set noreorder\nlhu %0, 0(%1)\nnop\nnop\nnop\nnop\nnop\nnop\n.set pop" : "=&r"(value) : "r"(address));
        return s_errors - before;
    }

    static int s_interruptsWereEnabled;
    static uint32_t s_old[3];
)

CESTER_BEFORE_ALL(device_size,
    s_interruptsWereEnabled = enterCriticalSection();
    s_old[0] = R32(DEV0);
    s_old[1] = R32(DEV4);
    s_old[2] = R32(DEV5);
    installExceptionHandlers(handler);
    syscall_flushCache();
)

CESTER_AFTER_ALL(device_size,
    R32(DEV0) = s_old[0];
    R32(DEV4) = s_old[1];
    R32(DEV5) = s_old[2];
    uninstallExceptionHandlers();
    syscall_flushCache();
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_BEFORE_EACH(device_size, testname, testindex,
    s_errors = 0;
    s_code = 0;
)

// The first and last voice registers, and the first and last reverb registers.
CESTER_MAYBE_TEST(spu_ignores_the_size, device_size,
    static const uint32_t regs[4] = {0xbf801c00, 0xbf801d7e, 0xbf801dc0, 0xbf801dfe};
    for (unsigned size = 0; size < 32; size++) {
        for (unsigned i = 0; i < 4; i++) R16(regs[i]) = 0;
        R32(DEV4) = withSize(s_old[1], size);
        uint32_t readBack = (R32(DEV4) >> 16) & 31;
        for (unsigned i = 0; i < 4; i++) R16(regs[i]) = 0x1230 + size * 16 + i;
        uint32_t inside[4];
        for (unsigned i = 0; i < 4; i++) inside[i] = R16(regs[i]);
        R32(DEV4) = s_old[1];
        cester_assert_uint_eq(size, readBack);
        for (unsigned i = 0; i < 4; i++) {
            uint32_t after = R16(regs[i]);
            cester_assert_uint_eq(0x1230 + size * 16 + i, inside[i]);
            cester_assert_uint_eq(0x1230 + size * 16 + i, after);
        }
    }
    for (unsigned i = 0; i < 4; i++) R16(regs[i]) = 0;
    cester_assert_uint_eq(0, s_errors);
)

// HINTMSK is written through port 2 in bank 1 and read through port 3 in bank
// 0. Bits 5-7 read 1.
CESTER_TEST(cdrom_ignores_the_size, device_size,
    R8(0xbf801800) = 0;
    uint32_t oldMask = R8(0xbf801803) & 0x1f;
    for (unsigned size = 0; size < 32; size++) {
        R32(DEV5) = withSize(s_old[2], size);
        uint32_t readBack = (R32(DEV5) >> 16) & 31;
        R8(0xbf801800) = 1;
        R8(0xbf801802) = 0x1f - size;
        R8(0xbf801800) = 0;
        uint32_t inside = R8(0xbf801803);
        R32(DEV5) = s_old[2];
        uint32_t after = R8(0xbf801803);
        cester_assert_uint_eq(size, readBack);
        cester_assert_uint_eq(0xff - size, inside);
        cester_assert_uint_eq(0xff - size, after);
    }
    R8(0xbf801800) = 1;
    R8(0xbf801802) = oldMask;
    R8(0xbf801800) = 0;
    cester_assert_uint_eq(0, s_errors);
)

// The control: 16 bytes for DEV0 instead of 512K.
CESTER_MAYBE_TEST(dev0_gives_a_bus_error_past_the_size, device_size,
    unsigned usual = loadErrors(0xbf001000);
    R32(DEV0) = withSize(s_old[0], 4);
    unsigned inside = loadErrors(0xbf000000);
    unsigned past = loadErrors(0xbf001000);
    R32(DEV0) = s_old[0];
    unsigned restored = loadErrors(0xbf001000);
    cester_assert_uint_eq(0, usual);
    cester_assert_uint_eq(0, inside);
    cester_assert_uint_eq(1, past);
    cester_assert_uint_eq(7, s_code);
    cester_assert_uint_eq(0, restored);
)
