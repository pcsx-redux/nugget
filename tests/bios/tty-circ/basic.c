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

#include <stdint.h>

#include "common/hardware/counters.h"
#include "common/hardware/pcsxhw.h"
#include "common/psxlibc/circularbuffer.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// The kernel's console input ring, C0:15 cdevinput, C0:17 circgetc and
// C0:18 circputc, driven directly on a ring the test owns.

CESTER_BODY(
    static struct CircularBuffer s_circ;

    static void resetCirc(uint32_t flags) {
        s_circ.flags = flags;
        s_circ.start = s_circ.end = s_circ.buffer;
    }

    // cester evaluates the received argument twice, so every read off the ring
    // goes through a local first.
    static int s_got;

    static int circCount() {
        int n = s_circ.start - s_circ.end;
        if (n < 0) n += sizeof(s_circ.buffer);
        return n;
    })

// clang-format off

CESTER_TEST(circFifoOrder, test_instance,
    resetCirc(0);
    syscall_circputc('a', &s_circ);
    syscall_circputc('b', &s_circ);
    syscall_circputc(0xff, &s_circ);
    cester_assert_int_eq(3, circCount());
    s_got = syscall_circgetc(&s_circ);
    cester_assert_int_eq('a', s_got);
    s_got = syscall_circgetc(&s_circ);
    cester_assert_int_eq('b', s_got);
    s_got = syscall_circgetc(&s_circ);
    cester_assert_int_eq(0xff, s_got);
    cester_assert_int_eq(0, circCount());
)

CESTER_TEST(circFullDropsAndWraps, test_instance,
    resetCirc(0);
    for (int i = 0; i < 300; i++) syscall_circputc(i, &s_circ);
    cester_assert_int_eq(255, circCount());
    for (int i = 0; i < 255; i++) {
        int c = syscall_circgetc(&s_circ);
        if (c != (i & 0xff)) cester_assert_int_eq(i & 0xff, c);
    }
    cester_assert_int_eq(0, circCount());
    // Both pointers now sit on the last slot, so these wrap.
    for (int i = 0; i < 10; i++) syscall_circputc(0x40 + i, &s_circ);
    cester_assert_int_eq(10, circCount());
    for (int i = 0; i < 10; i++) {
        s_got = syscall_circgetc(&s_circ);
        cester_assert_int_eq(0x40 + i, s_got);
    }
)

CESTER_TEST(cdevinputQueuesPlainBytes, test_instance,
    resetCirc(0);
    syscall_cdevinput(&s_circ, 'x');
    syscall_cdevinput(&s_circ, 0x104);
    syscall_cdevinput(&s_circ, 0);
    syscall_cdevinput(&s_circ, 3);
    cester_assert_int_eq(4, circCount());
    s_got = syscall_circgetc(&s_circ);
    cester_assert_int_eq('x', s_got);
    s_got = syscall_circgetc(&s_circ);
    cester_assert_int_eq(4, s_got);
    s_got = syscall_circgetc(&s_circ);
    cester_assert_int_eq(0, s_got);
    s_got = syscall_circgetc(&s_circ);
    cester_assert_int_eq(3, s_got);
)

CESTER_TEST(cdevinputFlowControl, test_instance,
    resetCirc(0);
    syscall_cdevinput(&s_circ, 'a');
    syscall_cdevinput(&s_circ, 0x13);
    cester_assert_uint_eq(PSXCIRC_STOPPED, s_circ.flags);
    syscall_cdevinput(&s_circ, 'b');
    syscall_cdevinput(&s_circ, 0x11);
    cester_assert_uint_eq(0, s_circ.flags);
    syscall_cdevinput(&s_circ, 'c');
    syscall_cdevinput(&s_circ, 0x93);
    cester_assert_uint_eq(PSXCIRC_STOPPED, s_circ.flags);
    syscall_cdevinput(&s_circ, 0x91);
    cester_assert_uint_eq(0, s_circ.flags);
    cester_assert_int_eq(2, circCount());
    s_got = syscall_circgetc(&s_circ);
    cester_assert_int_eq('a', s_got);
    s_got = syscall_circgetc(&s_circ);
    cester_assert_int_eq('c', s_got);
)

CESTER_TEST(cdevinputRawQueuesEverything, test_instance,
    resetCirc(PSXCIRC_RAW);
    syscall_cdevinput(&s_circ, 0x13);
    syscall_cdevinput(&s_circ, 0x11);
    cester_assert_uint_eq(PSXCIRC_RAW, s_circ.flags);
    cester_assert_int_eq(2, circCount());
    s_got = syscall_circgetc(&s_circ);
    cester_assert_int_eq(0x13, s_got);
    s_got = syscall_circgetc(&s_circ);
    cester_assert_int_eq(0x11, s_got);
)

CESTER_TEST(cdevinputStoppedRawDrops, test_instance,
    resetCirc(PSXCIRC_RAW | PSXCIRC_STOPPED);
    syscall_cdevinput(&s_circ, 'z');
    cester_assert_int_eq(0, circCount());
)

// About 600 cycles in the retail kernel. On a console this isn't checked: there
// the character goes out on the serial port of the test host.
CESTER_TEST(putcharTime, test_instance,
    unsigned cycles = 0;
    if (pcsx_present()) {
        int wasEnabled = enterCriticalSection();
        COUNTERS[2].mode = 0x200;
        for (int i = 0; i < 64; i++) {
            uint16_t start = COUNTERS[2].value;
            syscall_putchar(i == 63 ? '\n' : '.');
            cycles += (uint16_t)(COUNTERS[2].value - start) * 8;
        }
        if (wasEnabled) leaveCriticalSection();
    } else {
        ramsyscall_printf("putcharTime: NOT CHECKED on a console\n");
    }
    cester_assert_uint_lt(cycles / 64, 1500);
)
