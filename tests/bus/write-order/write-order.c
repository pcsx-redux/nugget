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

/* Loads from I/O registers right behind stores still waiting in the CPU's
 * write queue, where the load is in the same aligned 64-byte block as the
 * store that changes what it reads. Each case stores three times to the SPU, 8 cycles each,
 * then does that store and loads with the next instruction. The load may
 * never return the old value. Run through KUSEG and KSEG1, from the i-cache,
 * with and without the slow stores in front.
 */

#include "common/hardware/cdrom.h"
#include "common/hardware/hwregs.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
    static int s_interruptsWereEnabled;

#define SLOW "sh $0, 0x1c08(%1)\n sh $0, 0x1c08(%1)\n sh $0, 0x1c08(%1)\n"
#define NOPS "nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n"

    /* Runs the sequence three times, so that the last one comes from the i-cache. */
#define SEQUENCE(result, base, a, b, before, store, between, load) \
    for (int i_ = 0; i_ < 3; i_++) { \
        __asm__ volatile(".set push\n .set noreorder\n" before NOPS NOPS NOPS NOPS store between load \
                         " nop\n .set pop\n" : "=&r"(result) : "r"(base), "r"(a), "r"(b) : "memory"); \
    }

    /* Counter 2's target: write a, let it settle, write b, read at once. */
    static uint32_t targetAfterSlow(uint32_t base) {
        uint32_t r;
        SEQUENCE(r, base, 0x1111, 0x2222, "sw %2, 0x1128(%1)\n", SLOW "sw %3, 0x1128(%1)\n", "", "lw %0, 0x1128(%1)\n")
        return r & 0xffff;
    }
    static uint32_t targetAlone(uint32_t base) {
        uint32_t r;
        SEQUENCE(r, base, 0x1111, 0x2222, "sw %2, 0x1128(%1)\n", "sw %3, 0x1128(%1)\n", "", "lw %0, 0x1128(%1)\n")
        return r & 0xffff;
    }

    /* The CD-ROM bank: register 3 reads HINTMSK in bank 0 and HINTSTS in bank 1. */
    static uint32_t bankAfterSlow(uint32_t base, uint32_t from, uint32_t to) {
        uint32_t r;
        SEQUENCE(r, base, from, to, "sb %2, 0x1800(%1)\n", SLOW "sb %3, 0x1800(%1)\n", "", "lbu %0, 0x1803(%1)\n")
        return r;
    }
    static uint32_t bankSettled(uint32_t base, uint32_t to) {
        uint32_t r;
        SEQUENCE(r, base, to, to, "sb %2, 0x1800(%1)\n", "sb %3, 0x1800(%1)\n", NOPS NOPS NOPS NOPS, "lbu %0, 0x1803(%1)\n")
        return r;
    }

#define KUSEG 0x1f800000
#define KSEG1 0xbf800000
)

CESTER_BEFORE_ALL(write_order_tests,
    s_interruptsWereEnabled = enterCriticalSection();
    COUNTERS[2].mode = 0;
)

CESTER_AFTER_ALL(write_order_tests,
    COUNTERS[2].target = 0;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(counterTarget, write_order_tests,
    cester_assert_uint_eq(0x2222, targetAlone(KSEG1));
    cester_assert_uint_eq(0x2222, targetAlone(KUSEG));
    cester_assert_uint_eq(0x2222, targetAfterSlow(KSEG1));
    cester_assert_uint_eq(0x2222, targetAfterSlow(KUSEG));
)

CESTER_TEST(cdromBank, write_order_tests,
    uint32_t saved = bankSettled(KSEG1, 0) & 0x1f;
    CDROM_REG0 = 1;
    CDROM_REG2 = 0x18;
    uint32_t mask = bankSettled(KSEG1, 0);
    uint32_t status = bankSettled(KSEG1, 1);
    uint32_t r1 = bankAfterSlow(KSEG1, 0, 1);
    uint32_t r2 = bankAfterSlow(KUSEG, 0, 1);
    uint32_t r3 = bankAfterSlow(KSEG1, 1, 0);
    uint32_t r4 = bankAfterSlow(KUSEG, 1, 0);
    CDROM_REG0 = 1;
    CDROM_REG2 = saved;
    CDROM_REG0 = 0;
    cester_assert_uint_ne(mask, status);
    cester_assert_uint_eq(status, r1);
    cester_assert_uint_eq(status, r2);
    cester_assert_uint_eq(mask, r3);
    cester_assert_uint_eq(mask, r4);
)
