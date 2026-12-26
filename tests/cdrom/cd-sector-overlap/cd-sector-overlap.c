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
 * Which sector the data port gives when the next one arrives in the middle of
 * a pickup.
 *
 * ReadN runs at double speed in mode A0h. The sectors are called s0, s1, ...
 * from the first one of each sample on. PART takes 0, 12, 1024 or all 2340
 * bytes of s0, leaves the data request on (or has not set it yet: "off"), and
 * waits for the data ready of s1. Then it takes 32 bytes four times:
 *   pending  before the acknowledge, without touching the request
 *   set      before the acknowledge, after writing 80h again
 *   acked    after the acknowledge, without touching the request
 *   new      after writing 0, then 80h
 *
 * LATE acknowledges s0 a chosen time after it came, takes 12 bytes at once,
 * then writes 80h again and takes 32 more, as a game's handler does. "next" is
 * the time from the acknowledge to the next data ready, with the place of the
 * 12 and of the 32 bytes before it, and of 32 bytes after it.
 *
 * The place of the bytes is printed as sector:offset, s1:0 is the header of
 * s1. "none" means no data request in the status register, "?" bytes that are
 * in none of the sectors, or in more than one place.
 *
 * The sectors are the first four in a row from 00:02:20 on, in steps of 10,
 * that have different data everywhere it looks. On the test disc they are in
 * the program at its start, on a game disc in its first files. Takes less
 * than a minute. Probe only: no verdict, exits 0.
 */

#include <stdint.h>

#include "common/hardware/cdrom.h"
#include "common/hardware/hwregs.h"
#include "common/syscalls/syscalls.h"

#define T2_VALUE (*(volatile uint32_t *)0xbf801120)
#define T2_MODE (*(volatile uint32_t *)0xbf801124)

#define NSAMPLES 4
#define NSECTORS 4
#define SECTOR 2340u
#define TICKS_PER_MS 4234u  // sysclk/8
#define ANSWER_TIMEOUT (100u * TICKS_PER_MS)
#define SEEK_TIMEOUT (10000u * TICKS_PER_MS)
#define SECTOR_TIMEOUT (100u * TICKS_PER_MS)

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

// The cause that is there, or comes until the timeout; 0 if none does. It is
// not acknowledged.
static uint8_t waitCause(uint32_t timeout) {
    uint32_t t0 = now();
    uint8_t c;
    CDROM_REG0_UC = 1;
    do {
        c = CDROM_REG3_UC & 7;
    } while (!c && (now() - t0 < timeout));
    return c;
}

static void acknowledge(void) {
    CDROM_REG0_UC = 1;
    CDROM_REG3_UC = 0x1f;
    while (CDROM_REG0_UC & 0x20) (void)CDROM_REG1_UC;
}

// Waits for `wanted`, dropping sectors on the way. 1 if it came.
static int expect(uint8_t wanted, uint32_t timeout) {
    for (unsigned i = 0; i < 16; i++) {
        uint8_t c = waitCause(timeout);
        if (!c) return 0;
        acknowledge();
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
static void toMsf(uint32_t at, uint8_t *msf) {
    msf[0] = bcd(at / 4500);
    msf[1] = bcd(at / 75 % 60);
    msf[2] = bcd(at % 75);
}

static uint8_t s_sectors[NSECTORS][SECTOR];

enum { KEEP, SET, NEW };

// Takes `count` bytes. Returns 0 if the status register has no data request.
static int take(int request, uint8_t *to, unsigned count) {
    CDROM_REG0_UC = 0;
    if (request == NEW) CDROM_REG3_UC = 0;
    if (request != KEEP) CDROM_REG3_UC = 0x80;
    uint32_t t0 = now();
    while (!(CDROM_REG0_UC & 0x40)) {
        if (now() - t0 > TICKS_PER_MS / 4) return 0;
    }
    for (unsigned i = 0; i < count; i++) to[i] = CDROM_REG2_UC;
    return 1;
}

static int same(const uint8_t *a, const uint8_t *b, unsigned count) {
    for (unsigned i = 0; i < count; i++) {
        if (a[i] != b[i]) return 0;
    }
    return 1;
}

// Where these bytes are, as sector << 16 | offset. -1: nowhere, or not in one
// place only.
static int find(const uint8_t *bytes, unsigned count) {
    int found = -1;
    for (unsigned s = 0; s < NSECTORS; s++) {
        for (unsigned i = 0; i + count <= SECTOR; i++) {
            if (!same(&s_sectors[s][i], bytes, count)) continue;
            if (found >= 0) return -1;
            found = (s << 16) | i;
        }
    }
    return found;
}

static int startRead(uint32_t place) {
    static const uint8_t mode = 0xa0;
    uint8_t msf[3];
    toMsf(place, msf);
    if (!command(CDL_PAUSE, 0, 0) || !expect(2, SEEK_TIMEOUT)) return 0;
    CDROM_REG0_UC = 0;
    CDROM_REG3_UC = 0;
    return command(CDL_SETMODE, &mode, 1) && command(CDL_SETLOC, msf, 3) && command(CDL_READN, 0, 0) &&
           (waitCause(SEEK_TIMEOUT) == 1);
}

// Keeps the sectors from `place` on. 1 if the bytes this test takes from them
// can be told from all others.
static int learn(uint32_t place) {
    uint8_t msf[3];
    if (!startRead(place)) return 0;
    for (unsigned s = 0; s < NSECTORS; s++) {
        if (waitCause(SECTOR_TIMEOUT) != 1) return 0;
        acknowledge();
        if (!take(NEW, s_sectors[s], SECTOR)) return 0;
        toMsf(place + s, msf);
        if (!same(s_sectors[s], msf, 3)) return 0;
    }
    static const uint16_t offsets[] = {0, 12, 32, 44, 64, 76, 1024, 1056, 1088};
    for (unsigned s = 0; s < 3; s++) {
        for (unsigned i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
            if (find(&s_sectors[s][offsets[i]], 32) < 0) return 0;
        }
    }
    return 1;
}

static void print(const char *name, int got, const uint8_t *bytes, unsigned count) {
    ramsyscall_printf(" %s ", name);
    if (!got) {
        ramsyscall_printf("none");
        return;
    }
    int at = find(bytes, count);
    if (at < 0)
        ramsyscall_printf("?");
    else
        ramsyscall_printf("s%u:%u", at >> 16, at & 0xffff);
}

static void part(uint32_t place, int request, unsigned count) {
    static uint8_t first[SECTOR];
    uint8_t bytes[4][32];
    int got[4];
    ramsyscall_printf("PART %u %s:", count, request ? "on" : "off");
    if (!startRead(place)) {
        ramsyscall_printf(" no read\n");
        return;
    }
    acknowledge();
    if (request) take(NEW, first, count);
    if (waitCause(SECTOR_TIMEOUT) != 1) {
        ramsyscall_printf(" no s1\n");
        return;
    }
    got[0] = take(KEEP, bytes[0], 32);
    got[1] = take(SET, bytes[1], 32);
    acknowledge();
    got[2] = take(KEEP, bytes[2], 32);
    got[3] = take(NEW, bytes[3], 32);
    static const char *const names[] = {"pending", "set", "acked", "new"};
    for (unsigned i = 0; i < 4; i++) print(names[i], got[i], bytes[i], 32);
    ramsyscall_printf("\n");
}

static void late(uint32_t place, unsigned us) {
    uint8_t header[12], data[32], after[32];
    ramsyscall_printf("LATE %u:", us);
    if (!startRead(place)) {
        ramsyscall_printf(" no read\n");
        return;
    }
    waitTicks(us * TICKS_PER_MS / 1000u);
    acknowledge();
    uint32_t t0 = now();
    int gotHeader = take(NEW, header, 12);
    int gotData = take(SET, data, 32);
    uint8_t c = waitCause(SECTOR_TIMEOUT);
    uint32_t t = now() - t0;
    acknowledge();
    int gotAfter = take(NEW, after, 32);
    print("header", gotHeader, header, 12);
    print("data", gotData, data, 32);
    ramsyscall_printf(" next i%u@%u", c, toUs(t));
    print("then", gotAfter, after, 32);
    ramsyscall_printf("\n");
}

int main(void) {
    uint32_t sr;
    __asm__ volatile("mfc0 %0, $12" : "=r"(sr));
    uint32_t off = sr & ~1u;
    __asm__ volatile("mtc0 %0, $12; nop; nop" : : "r"(off));
    T2_MODE = 0x0200;  // sysclk/8, free-running, no IRQ
    s_last = T2_VALUE & 0xffff;
    CDROM_REG0_UC = 1;
    CDROM_REG2_UC = 0x1f;  // enable every cause
    CDROM_REG3_UC = 0x1f;
    ramsyscall_printf("CDOVERLAP-START\n");
    command(CDL_INIT, 0, 0);
    expect(2, SEEK_TIMEOUT);

    uint32_t place = 0;
    for (uint32_t at = 170; !place && at < 2250; at += 10) {
        if (learn(at)) place = at;
    }
    ramsyscall_printf("PLACE %u\n", place);
    if (place) {
        static const uint16_t counts[] = {0, 12, 1024, SECTOR};
        for (unsigned i = 0; i < NSAMPLES; i++) part(place, 0, 0);
        for (unsigned k = 0; k < sizeof(counts) / sizeof(counts[0]); k++) {
            for (unsigned i = 0; i < NSAMPLES; i++) part(place, 1, counts[k]);
        }
        // s1 is due at 6667.
        static const uint16_t delays[] = {5000, 6200, 6400, 6500, 6600, 6700, 6800, 7000, 8000, 14000};
        for (unsigned k = 0; k < sizeof(delays) / sizeof(delays[0]); k++) {
            for (unsigned i = 0; i < NSAMPLES; i++) late(place, delays[k]);
        }
    }

    command(CDL_INIT, 0, 0);
    expect(2, SEEK_TIMEOUT);
    ramsyscall_printf("CDOVERLAP-DONE\n");
    __asm__ volatile("mtc0 %0, $12; nop; nop" : : "r"(sr));
    return 0;
}
