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

/* I_STAT with interrupts 0-9 latched at the same time: bits 11-15 stay 0. Bits
 * 16-31 are not part of the register and read as whatever was on the bus.
 */

CESTER_BODY(
#define R32(a) (*(volatile uint32_t *)(a))
#define R16(a) (*(volatile uint16_t *)(a))
#define R8(a) (*(volatile uint8_t *)(a))
#define I_STAT 0xbf801070

    // Makes every source but the lightgun one (bit 10) ask for an interrupt.
    static void raiseAll() {
        for (unsigned t = 0; t < 3; t++) {
            R32(0xbf801108 + t * 16) = 100;
            R32(0xbf801104 + t * 16) = 0x58;             // reset at target, IRQ, repeat
        }
        R32(0xbf8010f4) = 0x7f000000;                    // DICR: clear old flags, the
        R32(0xbf8010f4) = 0x8000;                        // interrupt needs an edge, force
        R32(0xbf801810) = 0x1f000000;                    // GP0(1Fh)
        R16(0xbf80105a) = R16(0xbf80105a) | 0x0400;      // SIO1: TX interrupt
        R16(0xbf80104a) = 0x0040;                        // SIO0: reset
        R16(0xbf801048) = 0x000d;
        R16(0xbf80104e) = 0x0088;
        R16(0xbf80104a) = 0x0401;                        // SIO0: TX interrupt
        R16(0xbf801da4) = 0x0200;                        // SPU: interrupt at the address
        R16(0xbf801da6) = 0x0200;                        // the transfer below writes to
        R16(0xbf801daa) = 0x8040;
        for (unsigned i = 0; i < 1000; i++) (void)R16(0xbf801dae);
        R16(0xbf801da8) = 0;
        R16(0xbf801da8) = 0;
        R16(0xbf801daa) = 0x8050;
        R8(0xbf801800) = 1;
        R8(0xbf801802) = 0x1f;
        R8(0xbf801803) = 0x1f;
        R8(0xbf801800) = 0;
        R8(0xbf801801) = 1;                              // CD-ROM: GetStat
    }

    static int s_interruptsWereEnabled;
    static uint32_t s_oldIMASK;
    static uint32_t s_oldDICR;
    static uint16_t s_oldSpuControl;
    static uint16_t s_oldSio1Control;
    static uint8_t s_oldCdMask;
)

CESTER_BEFORE_ALL(istat_bits,
    s_interruptsWereEnabled = enterCriticalSection();
    s_oldIMASK = R32(0xbf801074);
    R32(0xbf801074) = 0;
    s_oldDICR = R32(0xbf8010f4) & 0xff0000;
    ramsyscall_printf("DICR on entry %08x\n", R32(0xbf8010f4));
    s_oldSpuControl = R16(0xbf801daa);
    s_oldSio1Control = R16(0xbf80105a);
    R8(0xbf801800) = 0;
    s_oldCdMask = R8(0xbf801803) & 0x1f;
)

CESTER_AFTER_ALL(istat_bits,
    for (unsigned t = 0; t < 3; t++) R32(0xbf801104 + t * 16) = 0;
    R32(0xbf8010f4) = s_oldDICR;
    R32(0xbf801814) = 0x02000000;
    R16(0xbf80105a) = s_oldSio1Control | 0x10;
    R16(0xbf80105a) = s_oldSio1Control;
    R16(0xbf80104a) = 0x0050;
    R16(0xbf80104a) = 0;
    R16(0xbf801daa) = s_oldSpuControl & ~0x40;
    R8(0xbf801800) = 1;
    R8(0xbf801803) = 0x1f;
    R8(0xbf801802) = s_oldCdMask;
    R8(0xbf801800) = 0;
    R32(I_STAT) = 0;
    R32(0xbf801074) = s_oldIMASK;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_MAYBE_TEST(bits_11_to_15_stay_zero, istat_bits,
    R32(I_STAT) = 0;
    raiseAll();
    uint32_t ones = 0;
    uint32_t last = 0;
    for (unsigned i = 0; i < 300000; i++) { // more than one frame, for the VBlank
        last = R32(I_STAT);
        ones |= last;
    }
    uint32_t half = R16(I_STAT);
    R32(I_STAT) = 0xffffffff;                // writing 1 sets nothing
    uint32_t afterOnes = R32(I_STAT) & 0xffff;
    ramsyscall_printf("I_STAT last %08x, all reads together %08x\n", last, ones);
    cester_assert_uint_eq(0x03ff, last & 0xffff);
    cester_assert_uint_eq(0x03ff, ones & 0xffff);
    cester_assert_uint_eq(0x03ff, half);
    cester_assert_uint_eq(0x03ff, afterOnes);
)

CESTER_TEST(nothing_latched_nothing_set, istat_bits,
    for (unsigned t = 0; t < 3; t++) R32(0xbf801104 + t * 16) = 0;
    R32(0xbf8010f4) = 0;
    R32(I_STAT) = 0xf800;
    uint32_t got = R32(I_STAT) & 0xf800;
    cester_assert_uint_eq(0, got);
)
