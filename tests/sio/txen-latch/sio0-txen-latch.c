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

// When SIO0 starts a transfer, and what TXEN has to do with it. The value of
// TXEN is stored with each write to the data register. The byte goes out if
// the stored value or the current one is 1. A cleared TXEN therefore does not
// hold back a byte written while it was set, and a second write replaces both
// the byte and the stored value.
//
// The bytes sent are counted through the receive FIFO: with /CS asserted,
// every byte shifted out also shifts one in, with or without a device.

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
    #define SIO0_DR (*(volatile uint8_t *)0xbf801040)
    #define SIO0_SR (*(volatile uint16_t *)0xbf801044)
    #define SIO0_SR32 (*(volatile uint32_t *)0xbf801044)
    #define SIO0_MR (*(volatile uint16_t *)0xbf801048)
    #define SIO0_CR (*(volatile uint16_t *)0xbf80104a)
    #define SIO0_BR (*(volatile uint16_t *)0xbf80104e)
    #define T2_VALUE (*(volatile uint16_t *)0xbf801120)
    #define T2_MODE (*(volatile uint16_t *)0xbf801124)
    #define TXEN_ON 3
    #define TXEN_OFF 2

    // The result of one case: bytes that went out by themselves, SR bits 0-2
    // at that point, and bytes that only went out once TXEN was set for good.
    struct Sent {
        int now;
        int late;
        unsigned status;
    };

    static int s_interruptsWereEnabled;
    static uint16_t s_mode;
    static uint16_t s_ctrl;
    static uint16_t s_baud;
    static uint16_t s_t2Mode;

    // Two milliseconds, more than the three bytes a case can send take.
    static void settle(void) {
        uint16_t start = T2_VALUE;
        while ((uint16_t)(T2_VALUE - start) < 8468);
    }

    static int drain(void) {
        int n = 0;
        while ((SIO0_SR & 2) && (n < 10)) {
            (void)SIO0_DR;
            n++;
        }
        return n;
    }

    static void begin(uint16_t ctrl) {
        SIO0_CR = 0x40;
        SIO0_CR = 0;
        SIO0_MR = 0x0d;
        SIO0_BR = 0x88;
        drain();
        SIO0_CR = ctrl;
        settle();
    }

    // Waits until the first byte has moved to the shifter, so that the data
    // register is free while the transmitter is still busy.
    static int waitShifting(void) {
        int n = 0;
        while (!(SIO0_SR & 1) && (n < 10000)) n++;
        return (SIO0_SR & 5) == 1;
    }

    // Returns right after a reload of the baud timer. The transmitter takes a byte at a fixed point of the timer's
    // count, and the next few writes all come before that point.
    static void waitReload(void) {
        uint32_t last = 0xffffffff;
        for (int i = 0; i < 1000; i++) {
            const uint32_t timer = SIO0_SR32 >> 11;
            if (timer > last) return;
            last = timer;
        }
    }

    static struct Sent end(const char* name) {
        struct Sent r;
        settle();
        r.status = SIO0_SR & 7;
        r.now = drain();
        SIO0_CR = TXEN_ON;
        settle();
        r.late = drain();
        ramsyscall_printf("TXEN %s: sent %d status %d late %d\n", name, r.now, r.status, r.late);
        return r;
    }
)

CESTER_BEFORE_ALL(sio0_txen,
    s_interruptsWereEnabled = enterCriticalSection();
    s_mode = SIO0_MR;
    s_ctrl = SIO0_CR;
    s_baud = SIO0_BR;
    s_t2Mode = T2_MODE;
    T2_MODE = 0x200;
)

CESTER_AFTER_ALL(sio0_txen,
    SIO0_CR = 0x40;
    SIO0_CR = 0;
    SIO0_MR = s_mode;
    SIO0_BR = s_baud;
    SIO0_CR = s_ctrl;
    T2_MODE = s_t2Mode;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(enabled_sends, sio0_txen,
    begin(TXEN_ON);
    SIO0_DR = 0;
    struct Sent r = end("on, write");
    cester_assert_int_eq(1, r.now);
    cester_assert_int_eq(0, r.late);
    cester_assert_uint_eq(7, r.status);
)

// With TXEN off the byte waits: SR.0 stays 0, SR.2 reads 1. Setting TXEN
// later sends it.
CESTER_TEST(disabled_waits, sio0_txen,
    begin(TXEN_OFF);
    SIO0_DR = 0;
    struct Sent r = end("off, write");
    cester_assert_int_eq(0, r.now);
    cester_assert_int_eq(1, r.late);
    cester_assert_uint_eq(4, r.status);
)

// The transmitter has not taken the byte yet when TXEN goes away here, see
// second_write_replaces_latch. The byte still goes out.
CESTER_TEST(cleared_after_write_still_sends, sio0_txen,
    begin(TXEN_ON);
    SIO0_DR = 0;
    SIO0_CR = TXEN_OFF;
    struct Sent r = end("on, write, off");
    cester_assert_int_eq(1, r.now);
    cester_assert_int_eq(0, r.late);
    cester_assert_uint_eq(7, r.status);
)

// The same short time with TXEN on, but after the write, sends nothing: it is
// the value at the write that counts, not the time TXEN was on.
CESTER_MAYBE_TEST(short_enable_after_write_does_not_send, sio0_txen,
    begin(TXEN_OFF);
    SIO0_DR = 0;
    SIO0_CR = TXEN_ON;
    SIO0_CR = TXEN_OFF;
    struct Sent r = end("off, write, on, off");
    cester_assert_int_eq(0, r.now);
    cester_assert_int_eq(1, r.late);
    cester_assert_uint_eq(4, r.status);
)

// A second write before the transmitter takes the first byte replaces the
// byte and the stored TXEN. If the transmitter looks between the last two
// writes, the first byte is on its way already.
CESTER_MAYBE_TEST(second_write_replaces_latch, sio0_txen,
    begin(TXEN_ON);
    waitReload();
    SIO0_DR = 0;
    SIO0_CR = TXEN_OFF;
    SIO0_DR = 0;
    struct Sent r = end("on, write, off, write");
    cester_assert_int_eq(0, r.now);
    cester_assert_int_eq(1, r.late);
    cester_assert_uint_eq(4, r.status);
)

// The same for a byte that waits behind one being shifted out.
CESTER_MAYBE_TEST(queued_byte_keeps_latch, sio0_txen,
    begin(TXEN_ON);
    SIO0_DR = 0;
    int shifting = waitShifting();
    SIO0_DR = 0;
    SIO0_CR = TXEN_OFF;
    struct Sent r = end("on, write, shifting, write, off");
    cester_assert_int_eq(1, shifting);
    cester_assert_int_eq(2, r.now);
    cester_assert_int_eq(0, r.late);
    cester_assert_uint_eq(7, r.status);
)

CESTER_MAYBE_TEST(queued_byte_written_disabled_waits, sio0_txen,
    begin(TXEN_ON);
    SIO0_DR = 0;
    int shifting = waitShifting();
    SIO0_CR = TXEN_OFF;
    SIO0_DR = 0;
    struct Sent r = end("on, write, shifting, off, write");
    cester_assert_int_eq(1, shifting);
    cester_assert_int_eq(1, r.now);
    cester_assert_int_eq(1, r.late);
    cester_assert_uint_eq(6, r.status);
)
