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

// Card link to a PocketStation, driven from the PS1 side.
//
// The PocketStation kernel answers BU command 5Bh FUNC 01h ("Get Memory
// Block") by sending up to 80h bytes from an arbitrary address back over
// the card link, and 5Ch FUNC 01h writes the other way. That reaches the
// PocketStation's own address space without running any code on it.
//
// Frame for a read, one row per exchange (reply is on the same row):
//
//     TX  81 5B 01 00 a0 a1 a2 a3 len 00 [00 x len] 00
//     RX  -- FL FF 05 -- -- -- -- --  L2 [data    ] FF
//
// Every frame is checked: every exchange but the last must /ACK, LEN1 must
// be 05, LEN2 must equal len, and the trailer must be FF. A frame failing any
// of those is printed BAD and its data must not be read as a value. A frame
// stops at the first missing /ACK, and nothing is sent before linkUp has found
// a PocketStation.
//
// Access width on the PocketStation: the kernel reads a 5Bh block with one
// 16bit load per byte sent, and stores a 5Ch block with 32bit stores where
// address and length allow it.

#pragma once

#include <stdint.h>

#include "common/hardware/hwregs.h"
#include "common/hardware/irq.h"
#include "common/hardware/sio.h"
#include "common/syscalls/syscalls.h"

static void busyLoop(int delay) {
    for (; delay >= 0; delay--) __asm__ __volatile__("");
}

static inline uint32_t irqDisable(void) {
    uint32_t sr, n;
    __asm__ volatile("mfc0 %0, $12" : "=r"(sr));
    n = sr & ~1u;
    __asm__ volatile("mtc0 %0, $12; nop; nop" : : "r"(n));
    return sr;
}

static inline void irqRestore(uint32_t sr) { __asm__ volatile("mtc0 %0, $12; nop; nop" : : "r"(sr)); }

// The PocketStation answers in ARM software, so it is slow to /ACK.
static int waitAck(void) {
    volatile int budget = 0x20000;
    while ((IREG & IRQ_CONTROLLER) == 0) {
        if (--budget <= 0) return 0;
    }
    IREG = ~IRQ_CONTROLLER;
    return 1;
}

static uint8_t exchange(uint8_t out, int* acked) {
    busyLoop(60);
    SIOS[0].fifo = out;
    busyLoop(60);
    SIOS[0].ctrl |= SIO_CTRL_ERRRES;
    IREG = ~IRQ_CONTROLLER;
    *acked = waitAck();
    busyLoop(40);
    return SIOS[0].fifo;
}

#define MAXF (12 + 0x80)
static uint8_t s_tx[MAXF];
static uint8_t s_rx[MAXF];
static uint8_t s_ack[MAXF];
static int s_port = -1;
// Set while reading the block with the serial number: keeps data out of dumps.
static int s_hideData = 0;

static uint16_t ctrlFor(int port) {
    uint16_t c = SIO_CTRL_TXEN | SIO_CTRL_DTR | SIO_CTRL_ACKIRQEN;
    if (port) c |= SIO_CTRL_PORTSEL;
    return c;
}

// Clock out n bytes of s_tx with the card selected. Returns number acked.
static int transact(int port, int n) {
    for (int i = 0; i < n; i++) {
        s_rx[i] = 0xff;
        s_ack[i] = 0;
    }
    if (port < 0) return 0;
    uint32_t sr = irqDisable();
    SIOS[0].ctrl = ctrlFor(port);
    busyLoop(300);
    (void)SIOS[0].fifo;
    int acks = 0, a;
    for (int i = 0; i < n; i++) {
        s_rx[i] = exchange(s_tx[i], &a);
        s_ack[i] = a;
        acks += a;
        if (!a) break;
    }
    SIOS[0].ctrl = 0;
    busyLoop(2000);
    irqRestore(sr);
    return acks;
}

// Every exchange but the last must have drawn an /ACK.
static int allAcked(int n) {
    for (int i = 0; i + 1 < n; i++) {
        if (!s_ack[i]) return 0;
    }
    return 1;
}

static void dumpRaw(int n) {
    ramsyscall_printf("  RAW");
    for (int i = 0; i < n; i++) {
        if (s_hideData && i >= 10) {
            ramsyscall_printf(" (data not printed)");
            break;
        }
        ramsyscall_printf(" %02x%s", s_rx[i], s_ack[i] ? "" : "!");
    }
    ramsyscall_printf("\n");
}

static int identify(int port) {
    s_tx[0] = 0x81;
    s_tx[1] = 0x58;
    for (int i = 2; i < 6; i++) s_tx[i] = 0;
    int acks = transact(port, 6);
    ramsyscall_printf("ID port %d acks=%d", port, acks);
    dumpRaw(6);
    // PocketStation 58h: FLAG, 02, 01, 01
    return s_rx[2] == 0x02 && s_rx[3] == 0x01 && s_rx[4] == 0x01;
}

// 5Bh FUNC 01h. Returns 1 if the frame is well formed; data in s_rx[10..].
static int readBlock(uint32_t addr, int len, int quiet) {
    int n = 0;
    s_tx[n++] = 0x81;
    s_tx[n++] = 0x5b;
    s_tx[n++] = 0x01;
    s_tx[n++] = 0x00;
    s_tx[n++] = addr & 0xff;
    s_tx[n++] = (addr >> 8) & 0xff;
    s_tx[n++] = (addr >> 16) & 0xff;
    s_tx[n++] = (addr >> 24) & 0xff;
    s_tx[n++] = len;
    s_tx[n++] = 0x00;
    for (int i = 0; i < len; i++) s_tx[n++] = 0x00;
    s_tx[n++] = 0x00;
    transact(s_port, n);
    int ok = allAcked(n) && s_rx[3] == 0x05 && s_rx[9] == len && s_rx[10 + len] == 0xff;
    if (!ok || !quiet) {
        ramsyscall_printf("RD %08x len=%02x %s", addr, len, ok ? "ok" : "BAD");
        dumpRaw(n);
    }
    return ok;
}

#if POCKETSTATION_TIMER || POCKETSTATION_WRITES
// 5Ch FUNC 01h, len bytes from buf. Returns 1 if the frame is well formed.
static int writeBlock(uint32_t addr, const uint8_t* buf, int len) {
    int n = 0;
    s_tx[n++] = 0x81;
    s_tx[n++] = 0x5c;
    s_tx[n++] = 0x01;
    s_tx[n++] = 0x00;
    s_tx[n++] = addr & 0xff;
    s_tx[n++] = (addr >> 8) & 0xff;
    s_tx[n++] = (addr >> 16) & 0xff;
    s_tx[n++] = (addr >> 24) & 0xff;
    s_tx[n++] = len;
    s_tx[n++] = 0x00;
    for (int i = 0; i < len; i++) s_tx[n++] = buf[i];
    s_tx[n++] = 0x00;
    transact(s_port, n);
    int ok = allAcked(n) && s_rx[3] == 0x05 && s_rx[9] == len && s_rx[10 + len] == 0xff;
    ramsyscall_printf("WR %08x len=%02x %s", addr, len, ok ? "ok" : "BAD");
    dumpRaw(n);
    return ok;
}

static int writeWord(uint32_t addr, uint32_t value) {
    uint8_t b[4] = {value & 0xff, (value >> 8) & 0xff, (value >> 16) & 0xff, value >> 24};
    return writeBlock(addr, b, 4);
}
#endif

static uint32_t readWord(uint32_t addr, int* ok) {
    *ok = readBlock(addr, 4, 1);
    return s_rx[10] | (s_rx[11] << 8) | (s_rx[12] << 16) | ((uint32_t)s_rx[13] << 24);
}

// Read a block three times. Returns 1 and the data if all three frames were
// good and equal, else prints each and returns 0.
static int readStable(uint32_t addr, uint8_t* data, int len) {
    int stable = 1;
    for (int r = 0; r < 3; r++) {
        if (!readBlock(addr, len, 1)) stable = 0;
        for (int i = 0; i < len; i++) {
            if (r && data[i] != s_rx[10 + i]) stable = 0;
            data[i] = s_rx[10 + i];
        }
        if (!stable) {
            ramsyscall_printf("UNSTABLE %08x read %d", addr, r);
            dumpRaw(11 + len);
        }
    }
    return stable;
}

// The same for one word. A failed read adds to *bad and returns DEADDEADh.
static uint32_t stableWord(uint32_t addr, int* bad) {
    uint8_t b[4];
    if (!readStable(addr, b, 4)) {
        (*bad)++;
        return 0xdeaddead;
    }
    return b[0] | (b[1] << 8) | (b[2] << 16) | ((uint32_t)b[3] << 24);
}

// Set up SIO0 and look for the PocketStation. A card that is asleep or still
// booting may miss the first select.
static int linkUp(void) {
    SIOS[0].ctrl = SIO_CTRL_IR;
    busyLoop(10);
    SIOS[0].baudRate = 0x0088;
    SIOS[0].mode = 13;
    SIOS[0].ctrl = 0;
    busyLoop(100);
    s_port = -1;
    for (int tries = 0; tries < 20 && s_port < 0; tries++) {
        for (int p = 0; p < 2; p++) {
            if (s_port < 0 && identify(p)) s_port = p;
        }
        if (s_port < 0) busyLoop(3000000);
    }
    ramsyscall_printf("PocketStation port %d\n", s_port);
    return s_port >= 0;
}
