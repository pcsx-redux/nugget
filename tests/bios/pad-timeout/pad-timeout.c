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

// How long the kernel's controller driver waits for /ACK. The driver is
// called directly with interrupts off, and the hardware execution breakpoint
// takes the time at four places in it: the write of the first byte, the end
// of that byte (SR.1 seen), the start of the wait loop, and the way out after
// the loop gave up.
//
// The driver finds its serial settings already made, so the character length
// is set to 5 bits here. No device answers after 5 clock pulses, so the case
// works with or without a controller plugged in. The driver only looks at SR.1
// for the end of a byte.
//
// The breakpoint can also skip the first wait, as if an /ACK had come. The
// driver then sends the second byte, with /CS released by the test so that no
// device can answer, and waits again. That wait has the same count, but no
// delay in front of it, so it is shorter.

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

CESTER_BODY(
    #define SIO0_MR (*(volatile uint16_t *)0xbf801048)
    #define SIO0_CR (*(volatile uint16_t *)0xbf80104a)
    #define SIO0_BR (*(volatile uint16_t *)0xbf80104e)
    #define T2_MODE (*(volatile uint16_t *)0xbf801124)
    #define IREG (*(volatile uint32_t *)0xbf801070)
    #define IRQ_CONTROLLER 0x80

    // Offsets are known to break-timer.s.
    struct BreakState {
        uint32_t saved[2];
        uint32_t index;
        uint32_t ctrl;
        uint32_t time[8];
        uint32_t at[8];
        uint32_t to[8];
    };
    struct BreakState g_breakState;
    void breakTimer(void);

    static int s_interruptsWereEnabled;
    static uint16_t s_mode;
    static uint16_t s_ctrl;
    static uint16_t s_baud;
    static uint16_t s_t2Mode;
    static uint8_t s_buffers[2][0x22];

    // The places in the driver, found by its instructions.
    static uint32_t s_driver;
    static uint32_t s_write;
    static uint32_t s_received;
    static uint32_t s_wait;
    static uint32_t s_acknowledged;
    static uint32_t s_received2;
    static uint32_t s_giveUp;

    static uint32_t* find(uint32_t* p, uint32_t opcode, int step) {
        for (int i = 0; p && (i < 200); i++) {
            if (*p == opcode) return p;
            p += step;
        }
        return 0;
    }

    static uint32_t branchTarget(uint32_t* p) { return (uint32_t)(p + 1 + (int16_t)(*p & 0xffff)); }

    // The loop is slti v0,v0,81; xori v0,v0,1; addiu t9,t8,1; bnez v0,<out>.
    static int findDriver(void) {
        uint32_t* p = (uint32_t*)0x80000500;
        uint32_t* loop = 0;
        for (int i = 0; i < 0x2000; i++) {
            if ((p[i] == 0x28420051) && (p[i + 1] == 0x38420001) && ((p[i + 3] >> 16) == 0x1440)) {
                loop = p + i;
                break;
            }
        }
        if (!loop) return 0;
        s_giveUp = branchTarget(loop + 3);
        uint32_t* start = find(loop, 0x27bdff98, -1);
        uint32_t* write = find(start, 0xa2390000, 1);
        uint32_t* received = find(write, 0x92200000, 1);
        uint32_t* wait = find(received, 0x8e0e0000, 1);
        uint32_t* received2 = find(wait, 0x92220000, 1);
        if (!received2 || ((wait[3] >> 16) != 0x15e0)) return 0;
        s_driver = (uint32_t)start;
        s_write = (uint32_t)write;
        s_received = (uint32_t)received;
        s_wait = (uint32_t)wait;
        s_acknowledged = branchTarget(wait + 3) - 4;
        s_received2 = (uint32_t)received2;
        return 1;
    }

    static void setBreak(int n, uint32_t at, uint32_t to) {
        g_breakState.at[n] = at;
        g_breakState.to[n] = to;
    }

    static int s_result;
    static int s_breaks;
    static uint32_t s_sawAck;

    // Calls the driver for one port, with the breaks set up by the caller.
    static void callDriver(int port) {
        volatile uint32_t* vector = (volatile uint32_t*)0x80000040;
        uint32_t saved[4];
        for (int i = 0; i < 4; i++) saved[i] = vector[i];
        uint32_t handler = (uint32_t)breakTimer;
        vector[0] = 0x3c1a0000 | (handler >> 16);
        vector[1] = 0x375a0000 | (handler & 0xffff);
        vector[2] = 0x03400008;
        vector[3] = 0;
        syscall_flushCache();
        SIO0_BR = 0x88;
        SIO0_MR = 0x01;
        s_buffers[port][0] = 0x55;
        g_breakState.index = 0;
        // Transmit, receive and /ACK interrupt on, /CS off.
        g_breakState.ctrl = 0x1005;
        T2_MODE = 0;
        // Compare the physical address: the kernel runs its code through
        // KUSEG addresses.
        __asm__ volatile("mtc0 $0, $7\nmtc0 %0, $11\nmtc0 %1, $3\nmtc0 %2, $7\nnop\nnop"
                         : : "r"(0x1fffffff), "r"(g_breakState.at[0]), "r"(0xe1800000));
        s_result = ((int (*)(int))(s_driver & 0x1fffffff))(port);
        __asm__ volatile("mtc0 $0, $7\nnop\nnop");
        s_sawAck = IREG & IRQ_CONTROLLER;
        for (int i = 0; i < 4; i++) vector[i] = saved[i];
        syscall_flushCache();
        s_breaks = g_breakState.index / 4;
    }

    static int between(int from, int to) {
        return (uint16_t)(g_breakState.time[to] - g_breakState.time[from]);
    }

    static int s_firstByte;
    static int s_firstTimeout;
    static int s_loop;
    static int s_secondTimeout;

    static void timeFirst(int port) {
        setBreak(0, s_write, 0);
        setBreak(1, s_received, 0);
        setBreak(2, s_wait, 0);
        setBreak(3, s_giveUp, 0);
        setBreak(4, 0, 0);
        ramsyscall_printf("PADTIMEOUT port %d, first byte\n", port);
        callDriver(port);
        s_firstByte = between(0, 1);
        s_firstTimeout = between(1, 3);
        s_loop = between(2, 3);
        ramsyscall_printf("PADTIMEOUT   breaks %d, result %x, status %02x, byte %d, end of byte to timeout %d, loop %d\n",
                          s_breaks, s_result, s_buffers[port][0], s_firstByte, s_firstTimeout, s_loop);
    }

    static void timeSecond(int port) {
        setBreak(0, s_write, 0);
        setBreak(1, s_wait, s_acknowledged);
        setBreak(2, s_received2, 0);
        setBreak(3, s_giveUp, 0);
        setBreak(4, 0, 0);
        ramsyscall_printf("PADTIMEOUT port %d, second byte\n", port);
        callDriver(port);
        s_secondTimeout = between(2, 3);
        ramsyscall_printf("PADTIMEOUT   breaks %d, result %x, status %02x, end of byte to timeout %d\n", s_breaks,
                          s_result, s_buffers[port][0], s_secondTimeout);
    }
)

CESTER_BEFORE_ALL(pad_timeout,
    s_interruptsWereEnabled = enterCriticalSection();
    s_mode = SIO0_MR;
    s_ctrl = SIO0_CR;
    s_baud = SIO0_BR;
    s_t2Mode = T2_MODE;
    syscall_initPad(s_buffers[0], 0x22, s_buffers[1], 0x22);
    // initPad may leave the critical section.
    enterCriticalSection();
)

CESTER_AFTER_ALL(pad_timeout,
    SIO0_CR = 0x40;
    SIO0_CR = 0;
    SIO0_MR = s_mode;
    SIO0_BR = s_baud;
    SIO0_CR = s_ctrl;
    IREG = ~IRQ_CONTROLLER;
    T2_MODE = s_t2Mode;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(finds_the_driver, pad_timeout,
    int found = findDriver();
    ramsyscall_printf("PADTIMEOUT driver %08x, give up at %08x\n", s_driver, s_giveUp);
    cester_assert_int_eq(1, found);
)

// After the first byte: about 1000 cycles of delay, then the wait loop. In
// total about 3530 cycles, 104 us. The four breaks and the result say that
// the driver really left through the timeout, and that no /ACK came.
CESTER_TEST(first_byte, pad_timeout,
    for (int port = 0; port < 2; port++) {
        timeFirst(port);
        cester_assert_int_eq(4, s_breaks);
        cester_assert_uint_eq(0xffff, s_result);
        cester_assert_uint_eq(0xff, s_buffers[port][0]);
        cester_assert_uint_eq(0, s_sawAck);
        cester_assert_int_ge(s_firstTimeout, 3480);
        cester_assert_int_le(s_firstTimeout, 3580);
        cester_assert_int_ge(s_loop, 2490);
        cester_assert_int_le(s_loop, 2570);
    }
)

// After a later byte: the loop alone, about 75 us.
CESTER_TEST(second_byte, pad_timeout,
    for (int port = 0; port < 2; port++) {
        timeSecond(port);
        cester_assert_int_eq(4, s_breaks);
        cester_assert_uint_eq(0xffff, s_result);
        cester_assert_uint_eq(0xff, s_buffers[port][0]);
        cester_assert_uint_eq(0, s_sawAck);
        cester_assert_int_ge(s_secondTimeout, 2490);
        cester_assert_int_le(s_secondTimeout, 2620);
    }
)
