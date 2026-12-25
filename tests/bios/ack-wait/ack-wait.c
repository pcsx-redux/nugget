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

// How long OpenBIOS waits for the /ACK of a controller. pad-timeout measures
// 2490 to 2620 cycles for the retail kernel's wait. This times the function
// itself, linked in here, because a console does not run OpenBIOS. Nothing is
// sent, so the slots do not matter.

#include "common/hardware/hwregs.h"
#include "common/hardware/irq.h"
#include "common/syscalls/syscalls.h"

#define SHORTEST 2490
// The emulator charges about two cycles for an instruction, which makes 3904.
#ifdef PCSX_TESTS
#define LONGEST 4700
#else
#define LONGEST 2620
#endif

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
    int waitForAck();
)

CESTER_TEST(waits_as_long_as_the_retail_kernel, ti,
    enterCriticalSection();
    uint16_t mode = COUNTERS[2].mode;
    COUNTERS[2].mode = 0;
    IREG = ~IRQ_CONTROLLER;
    // The second run comes from the instruction cache alone.
    int result = 0;
    uint32_t took[2];
    for (int i = 0; i < 2; i++) {
        uint32_t start = COUNTERS[2].value;
        result |= waitForAck();
        took[i] = (COUNTERS[2].value - start) & 0xffff;
    }
    COUNTERS[2].mode = mode;
    leaveCriticalSection();
    ramsyscall_printf("ACKWAIT %d cycles, then %d, result %x\n", took[0], took[1], result);
    cester_assert_int_eq(0, result);
    cester_assert_uint_ge(took[0], SHORTEST);
    cester_assert_uint_le(took[0], LONGEST);
    cester_assert_uint_ge(took[1], SHORTEST);
    cester_assert_uint_le(took[1], LONGEST);
)
