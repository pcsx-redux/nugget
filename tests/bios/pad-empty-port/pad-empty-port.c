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

// What the kernel's controller driver does with an empty port: it waits for the
// /ACK of the first byte, selects the other port for a moment, and lets go.
// setup.lua takes the controllers out and writes down the accesses to SIO0 with
// their times, so this runs in the emulator only, with the interpreter and
// -debugger for the breakpoints. It passes on the SCPH-5501's image too. The
// times are the emulator's, which charges about two cycles for an instruction;
// on a console ack-wait and pad-timeout measure the wait.

#include <stdint.h>

#include "common/hardware/hwregs.h"
#include "common/hardware/pcsxhw.h"
#include "common/kernel/openbios.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
    static uint8_t s_pad[2][0x22];

    static void waitLines(uint32_t count) {
        uint32_t start = COUNTERS[1].value;
        while (((COUNTERS[1].value - start) & 0xffff) < count) __asm__ volatile("" : : : "memory");
    }

    struct Access {
        uint32_t cycle;
        uint32_t value;
    };
)

CESTER_TEST(gives_up_on_an_empty_port, ti,
    volatile uint32_t *count = (volatile uint32_t *)0x1f800000;
    struct Access *log = (struct Access *)0x1f800004;
    COUNTERS[1].mode = 0x100;
    syscall_initPad(s_pad[0], 0x22, s_pad[1], 0x22);
    syscall_startPad();
    waitLines(1000);
    *count = 0;
    pcsx_execSlot(1);
    waitLines(1000);
    pcsx_execSlot(2);
    syscall_stopPad();
    int openBios = isOpenBiosPresent();
    int entries = *count;
    int seen[2] = {0, 0};
    // The way out: the byte is read, the other port is selected, nothing is.
    for (int i = 2; i < entries; i++) {
        if (log[i].value != 0 || log[i - 2].value != 0xffffffff) continue;
        uint32_t select = log[i - 1].value;
        uint32_t wait = log[i - 1].cycle - log[i - 2].cycle;
        uint32_t pulse = log[i].cycle - log[i - 1].cycle;
        int port = select == 0x0002;
        if (seen[port]++ == 0) ramsyscall_printf("PADEMPTY port %d: %d cycles to the end of the wait, then CTRL %04x for %d\n", port + 1, wait, select, pulse);
        cester_assert_uint_eq(port ? 0x0002 : 0x2002, select);
        // 4605 on OpenBIOS and 2785 on the retail kernel, with the delay
        // before the wait.
        cester_assert_uint_ge(wait, openBios ? 3900 : 2400);
        cester_assert_uint_le(wait, openBios ? 5200 : 3200);
        cester_assert_uint_ge(pulse, 100);
        cester_assert_uint_le(pulse, 300);
    }
    cester_assert_int_eq(0xff, s_pad[0][0]);
    cester_assert_int_eq(0xff, s_pad[1][0]);
    cester_assert_int_ge(seen[0], 2);
    cester_assert_int_ge(seen[1], 2);
)
