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

#pragma once

// Frames on the controller and memory card port, driven through SIO0 directly,
// with the time of every /ACK. Root counter 2 has to run at the system clock.

#include <stdint.h>

#include "common/hardware/hwregs.h"
#include "common/hardware/irq.h"
#include "common/hardware/sio.h"
#include "common/syscalls/syscalls.h"

#define SIO0_T2_VALUE (*(volatile uint16_t*)0xbf801120)
#define SIO0_T2_MODE (*(volatile uint16_t*)0xbf801124)
#define SIO0_CYCLES_PER_MS 33869u
#define SIO0_MAX_FRAME 160

// Reply byte n came in while byte n went out. s_ack is the time from the write
// of the byte to the IRQ7 of its /ACK in CPU cycles, or -1 without one.
static uint8_t s_rx[SIO0_MAX_FRAME];
static int s_ack[SIO0_MAX_FRAME];

static void sio0Wait(uint32_t cycles) {
    uint32_t elapsed = 0;
    uint16_t last = SIO0_T2_VALUE;
    while (elapsed < cycles) {
        uint16_t now = SIO0_T2_VALUE;
        elapsed += (uint16_t)(now - last);
        last = now;
    }
}

static void sio0Select(int port) {
    SIOS[0].ctrl = SIO_CTRL_IR;
    SIOS[0].ctrl = 0;
    SIOS[0].mode = 0xd;       // MUL1, 8 bits, no parity
    SIOS[0].baudRate = 0x88;  // 250 kHz
    sio0Wait(700);
    SIOS[0].ctrl = SIO_CTRL_TXEN | SIO_CTRL_DTR | SIO_CTRL_ACKIRQEN | (port ? SIO_CTRL_PORTSEL : 0);
    while (SIOS[0].stat & SIO_STAT_RXRDY) (void)SIOS[0].fifo;
    sio0Wait(1500);
}

static void sio0Deselect(void) {
    SIOS[0].ctrl = 0;
    sio0Wait(700);
}

static uint8_t sio0Byte(uint8_t out, int timeout, int* ack) {
    uint16_t start, elapsed;
    int i;
    SIOS[0].ctrl |= SIO_CTRL_ERRRES;
    IREG = ~IRQ_CONTROLLER;
    start = SIO0_T2_VALUE;
    SIOS[0].fifo = out;
    *ack = -1;
    do {
        uint32_t irq = IREG & IRQ_CONTROLLER;
        elapsed = SIO0_T2_VALUE - start;
        if (irq) {
            *ack = elapsed;
            break;
        }
    } while (elapsed < timeout);
    for (i = 0; i < 20000 && !(SIOS[0].stat & SIO_STAT_RXRDY); i++) __asm__ volatile("");
    out = SIOS[0].fifo;
    // The pin has to go back up before the next byte.
    for (i = 0; i < 2000 && (SIOS[0].stat & SIO_STAT_ACK); i++) __asm__ volatile("");
    sio0Wait(300);
    return out;
}

// Sends all n bytes, also after a missing /ACK. timeout is below 65536 cycles.
static void sio0Frame(int port, const uint8_t* out, int n, int timeout) {
    int i;
    sio0Select(port);
    for (i = 0; i < n; i++) s_rx[i] = sio0Byte(out[i], timeout, &s_ack[i]);
    sio0Deselect();
}

// Prints reply bytes from..to-1, with a ! after each one that got no /ACK.
static void sio0Print(const char* what, int from, int to) {
    int i;
    ramsyscall_printf("%s:", what);
    for (i = from; i < to; i++) ramsyscall_printf(" %02x%s", s_rx[i], s_ack[i] < 0 ? "!" : "");
    ramsyscall_printf("\n");
}
