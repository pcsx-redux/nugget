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
 * What the probes of the CD-ROM drive share: a clock on root counter 2, and
 * commands with every interrupt masked at the CPU and polled at the drive.
 */

#pragma once

#include <stdint.h>

#include "common/hardware/cdrom.h"
#include "common/hardware/hwregs.h"
#include "common/syscalls/syscalls.h"

#define T2_VALUE (*(volatile uint32_t *)0xbf801120)
#define T2_MODE (*(volatile uint32_t *)0xbf801124)

#define TICKS_PER_MS 4234u  // sysclk/8
#define ANSWER_TIMEOUT (100u * TICKS_PER_MS)
#define SEEK_TIMEOUT (10000u * TICKS_PER_MS)

static uint32_t s_ext, s_last;

// Extended sysclk/8 count. Called often enough (every poll) that the 16-bit
// counter cannot wrap twice between calls.
static inline uint32_t now(void) {
    uint32_t v = T2_VALUE & 0xffff;
    if (v < s_last) s_ext += 0x10000;
    s_last = v;
    return s_ext + v;
}

static void waitTicks(uint32_t ticks) {
    uint32_t t0 = now();
    while (now() - t0 < ticks);
}

// 8 / 33.8688 MHz = 0.23621 us. Good for 85 s.
static unsigned toUs(uint32_t ticks) {
    return (ticks / 1000u) * 236u + (ticks / 1000u) * 21u / 100u + (ticks % 1000u) * 236u / 1000u;
}

static void write(uint8_t cmd, const uint8_t *params, unsigned count) {
    CDROM_REG0_UC = 0;
    for (unsigned i = 0; i < count; i++) CDROM_REG2_UC = params[i];
    CDROM_REG1_UC = cmd;
}

// The next cause, acknowledged and its response dropped; 0 on timeout.
static uint8_t nextCause(uint32_t from, uint32_t timeout, uint32_t *at) {
    uint32_t t;
    uint8_t c;
    CDROM_REG0_UC = 1;
    do {
        c = CDROM_REG3_UC & 7;
        t = now();
    } while (!c && (t - from < timeout));
    if (at) *at = t;
    if (!c) return 0;
    while (CDROM_REG0_UC & 0x20) (void)CDROM_REG1_UC;
    CDROM_REG0_UC = 1;
    CDROM_REG3_UC = 0x1f;
    return c;
}

// Waits for `wanted`, dropping sectors on the way. 1 if it came.
static int expect(uint8_t wanted, uint32_t timeout) {
    for (unsigned i = 0; i < 16; i++) {
        uint8_t c = nextCause(now(), timeout, 0);
        if (c == wanted) return 1;
        if (c != 1) return 0;
    }
    return 0;
}

static int command(uint8_t cmd, const uint8_t *params, unsigned count) {
    // The drive wants a moment between an acknowledge and the next command.
    waitTicks(TICKS_PER_MS / 2);
    write(cmd, params, count);
    return expect(3, ANSWER_TIMEOUT);
}

static uint8_t bcd(unsigned v) { return ((v / 10) << 4) | (v % 10); }
static unsigned fromBcd(uint8_t v) { return (v >> 4) * 10 + (v & 15); }

static void toMsf(uint32_t at, uint8_t *msf) {
    msf[0] = bcd(at / 4500);
    msf[1] = bcd(at / 75 % 60);
    msf[2] = bcd(at % 75);
}

// Where the sector just announced comes from, by its header; 0 if no data came.
static uint32_t sectorPlace(void) {
    uint8_t h[4];
    CDROM_REG0_UC = 0;
    CDROM_REG3_UC = 0;
    CDROM_REG3_UC = 0x80;
    uint32_t t0 = now();
    while (!(CDROM_REG0_UC & 0x40)) {
        if (now() - t0 > TICKS_PER_MS / 2) return 0;
    }
    for (unsigned i = 0; i < 4; i++) h[i] = CDROM_REG2_UC;
    CDROM_REG3_UC = 0;
    return (fromBcd(h[0]) * 60 + fromBcd(h[1])) * 75 + fromBcd(h[2]);
}

static uint32_t s_sr;

// Takes the clock and the drive, and initializes the drive.
static void probeStart(void) {
    __asm__ volatile("mfc0 %0, $12" : "=r"(s_sr));
    uint32_t off = s_sr & ~1u;
    __asm__ volatile("mtc0 %0, $12; nop; nop" : : "r"(off));
    T2_MODE = 0x0200;  // sysclk/8, free-running, no IRQ
    s_last = T2_VALUE & 0xffff;
    CDROM_REG0_UC = 1;
    CDROM_REG2_UC = 0x1f;  // enable every cause
    CDROM_REG3_UC = 0x1f;
    command(CDL_INIT, 0, 0);
    expect(2, SEEK_TIMEOUT);
}

// Leaves the drive initialized again.
static void probeEnd(void) {
    command(CDL_INIT, 0, 0);
    expect(2, SEEK_TIMEOUT);
    __asm__ volatile("mtc0 %0, $12; nop; nop" : : "r"(s_sr));
}
