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

/*
 * Acknowledge order between an I/O port and I_STAT, on SIO1. With TXIEN set
 * and the transmitter idle the interrupt condition holds all the time, so
 * SR bit 9 comes back right after every acknowledge through CTRL bit 4.
 *
 * Farm consoles run their monitor over SIO1. MODE and BAUD stay as they are,
 * CTRL is put back, and nothing prints while it is changed: all arms run in
 * BEFORE_ALL and the tests only grade the readings.
 */

#include "common/hardware/hwregs.h"
#include "common/hardware/irq.h"
#include "common/syscalls/syscalls.h"

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

#define SIO1_STAT HW_U32(0xbf801054)
#define SIO1_MODE HW_U16(0xbf801058)
#define SIO1_CTRL HW_U16(0xbf80105a)
#define SIO1_BAUD HW_U16(0xbf80105e)
#define CTRL_ACK 0x0010
#define CTRL_TXIEN 0x0400
#define STAT_IRQ 0x0200

CESTER_BODY(
enum { TX_OFF, TX_ON, ISTAT_ONLY, ISTAT_THEN_PORT, PORT_THEN_ISTAT, PORT_THEN_ISTAT_THEN_PORT, ARMS };

struct Reading {
    int raised;  /* I_STAT bit 8 before the acknowledge */
    int txien;   /* CTRL bit 10 as read back in the arm */
    int atOnce;  /* I_STAT bit 8 a few reads after the acknowledge */
    int back;    /* I_STAT bit 8 at any time in the 100 ms after it */
    int held;    /* SR bit 9 set on every read in that time */
    int ever;    /* SR bit 9 set on any read in that time */
};
static struct Reading s_arm[ARMS];
static uint32_t s_idle; /* SR bits 0 and 2 before the first arm: nothing to send */
static uint16_t s_saved[3];
static uint16_t s_restored[3];

static void runArm(int arm, uint16_t off) {
    uint16_t on = off | CTRL_TXIEN;
    struct Reading *r = &s_arm[arm];
    SIO1_CTRL = off;
    SIO1_CTRL = off | CTRL_ACK;
    (void)SIO1_STAT;
    IREG = ~IRQ_SIO;
    if (arm != TX_OFF) SIO1_CTRL = on;
    for (int i = 0; i < 100; i++) (void)SIO1_STAT;
    r->raised = !!(IREG & IRQ_SIO);
    r->txien = !!(SIO1_CTRL & CTRL_TXIEN);
    switch (arm) {
        case ISTAT_ONLY:
            IREG = ~IRQ_SIO;
            break;
        case ISTAT_THEN_PORT:
            IREG = ~IRQ_SIO;
            SIO1_CTRL = on | CTRL_ACK;
            break;
        case PORT_THEN_ISTAT:
        case PORT_THEN_ISTAT_THEN_PORT:
            SIO1_CTRL = on | CTRL_ACK;
            (void)SIO1_STAT;
            IREG = ~IRQ_SIO;
            (void)IREG;
            if (arm == PORT_THEN_ISTAT_THEN_PORT) SIO1_CTRL = on | CTRL_ACK;
            break;
    }
    for (int i = 0; i < 4; i++) (void)SIO1_STAT;
    r->atOnce = !!(IREG & IRQ_SIO);
    r->back = 0;
    r->held = 1;
    r->ever = 0;
    COUNTERS[2].mode = 0;
    uint32_t elapsed = 0;
    uint16_t last = COUNTERS[2].value;
    while (elapsed < 3386880) {
        if (IREG & IRQ_SIO) r->back = 1;
        if (SIO1_STAT & STAT_IRQ) {
            r->ever = 1;
        } else {
            r->held = 0;
        }
        uint16_t now = COUNTERS[2].value;
        elapsed += (uint16_t)(now - last);
        last = now;
    }
}

static int s_interruptsWereEnabled;
)

CESTER_BEFORE_ALL(sio1_ack,
    s_interruptsWereEnabled = enterCriticalSection();
    uint32_t imask = IMASK;
    IMASK = 0;
    /* let the last byte of the monitor leave */
    for (int i = 0; i < 1000000 && (SIO1_STAT & 5) != 5; i++) {}
    s_idle = SIO1_STAT & 5;
    s_saved[0] = SIO1_MODE;
    s_saved[1] = SIO1_CTRL;
    s_saved[2] = SIO1_BAUD;
    uint16_t off = s_saved[1] & ~(CTRL_ACK | CTRL_TXIEN);
    for (int arm = 0; arm < ARMS; arm++) runArm(arm, off);
    SIO1_CTRL = off;
    SIO1_CTRL = off | CTRL_ACK;
    SIO1_CTRL = s_saved[1];
    IREG = ~IRQ_SIO;
    s_restored[0] = SIO1_MODE;
    s_restored[1] = SIO1_CTRL;
    s_restored[2] = SIO1_BAUD;
    IMASK = imask;
    static const char *const names[] = {"txien-off", "txien-on", "istat", "istat-port", "port-istat", "port-istat-port"};
    ramsyscall_printf("OBS sio1 idle sr=%x ctrl=%04x\n", s_idle, s_saved[1]);
    for (int arm = 0; arm < ARMS; arm++) {
        ramsyscall_printf("OBS sio1 %s: txien=%d raised=%d at-once=%d back=%d sr9 held=%d ever=%d\n", names[arm],
                          s_arm[arm].txien, s_arm[arm].raised, s_arm[arm].atOnce, s_arm[arm].back, s_arm[arm].held,
                          s_arm[arm].ever);
    }
)

CESTER_AFTER_ALL(sio1_ack,
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(sio1_registers_restored, sio1_ack,
    for (int i = 0; i < 3; i++) cester_assert_uint_eq(s_saved[i], s_restored[i]);
)

CESTER_TEST(txien_raises_irq_when_idle, sio1_ack,
    cester_assert_uint_eq(5, s_idle);
    cester_assert_int_eq(0, s_arm[TX_OFF].txien);
    cester_assert_int_eq(0, s_arm[TX_OFF].ever);
    cester_assert_int_eq(0, s_arm[TX_OFF].raised);
    cester_assert_int_eq(0, s_arm[TX_OFF].back);
    for (int arm = TX_ON; arm < ARMS; arm++) {
        cester_assert_int_eq(1, s_arm[arm].txien);
        cester_assert_int_eq(1, s_arm[arm].raised);
    }
    cester_assert_int_eq(1, s_arm[TX_ON].held);
)

/* I_STAT first, then the port: SR bit 9 drops and rises again after I_STAT was cleared, so the edge is seen. */
CESTER_TEST(istat_then_port_sees_next_irq, sio1_ack,
    cester_assert_int_eq(1, s_arm[ISTAT_THEN_PORT].atOnce);
)

/* The port first: SR bit 9 is up again before I_STAT is cleared, and no further edge comes. */
CESTER_TEST(port_then_istat_loses_next_irq, sio1_ack,
    cester_assert_int_eq(0, s_arm[PORT_THEN_ISTAT].back);
    cester_assert_int_eq(1, s_arm[PORT_THEN_ISTAT].held);
)

/* Without the port acknowledge there is no edge either; one more port acknowledge brings the interrupt back. */
CESTER_TEST(edge_needs_port_acknowledge, sio1_ack,
    cester_assert_int_eq(0, s_arm[ISTAT_ONLY].back);
    cester_assert_int_eq(1, s_arm[ISTAT_ONLY].held);
    cester_assert_int_eq(1, s_arm[PORT_THEN_ISTAT_THEN_PORT].atOnce);
)
