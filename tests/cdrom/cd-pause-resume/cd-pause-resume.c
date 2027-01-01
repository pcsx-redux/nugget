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
 * Where a read goes on after a Pause, when no Setloc came in between.
 *
 * Setloc, ReadN, and a Pause 300 us after the n-th sector. Once the Pause is
 * complete, ReadN again. The distance on the disc from the last sector before
 * the Pause to the first one after it is printed, 0 being the same one again:
 * -1(+1, 107368 131938) is one sector back and then the one after that, with a
 * Pause of 107368 us and 131938 us from the second ReadN to its first sector.
 * [1 late] is a sector that came between the Pause and its completion.
 *
 * PLAIN is that, IDLE waits 100 ms before the second ReadN, and LOADER sends a
 * SeekL after the Setloc, and a Setmode with the same mode before each ReadN,
 * as Rise 2 does. LATE sends the Pause later after the sector.
 *
 * Needs a disc of 20 seconds or more. Takes about two minutes. Probe only: no
 * verdict, exits 0.
 */

#include <stdint.h>

#include "common/hardware/cdrom.h"
#include "common/hardware/hwregs.h"
#include "common/syscalls/syscalls.h"

#define T2_VALUE (*(volatile uint32_t*)0xbf801120)
#define T2_MODE (*(volatile uint32_t*)0xbf801124)

#define NSAMPLES 3
#define TICKS_PER_MS 4234u  // sysclk/8
#define ANSWER_TIMEOUT (100u * TICKS_PER_MS)
#define SEEK_TIMEOUT (10000u * TICKS_PER_MS)

#define PLACE 900u  // 00:12:00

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

static void write(uint8_t cmd, const uint8_t* params, unsigned count) {
    CDROM_REG0_UC = 0;
    for (unsigned i = 0; i < count; i++) CDROM_REG2_UC = params[i];
    CDROM_REG1_UC = cmd;
}

// The next cause, acknowledged and its response dropped; 0 on timeout.
static uint8_t nextCause(uint32_t from, uint32_t timeout, uint32_t* at) {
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

static int command(uint8_t cmd, const uint8_t* params, unsigned count) {
    // The drive wants a moment between an acknowledge and the next command.
    waitTicks(TICKS_PER_MS / 2);
    write(cmd, params, count);
    return expect(3, ANSWER_TIMEOUT);
}

static uint8_t bcd(unsigned v) { return ((v / 10) << 4) | (v % 10); }
static unsigned fromBcd(uint8_t v) { return (v >> 4) * 10 + (v & 15); }

static void toMsf(uint32_t at, uint8_t* msf) {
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

#define LOADER 1
#define IDLE 2

// Reads `count` sectors, and keeps where the last one was and when it came.
static int sectors(unsigned count, uint32_t* place, uint32_t* at) {
    for (unsigned i = 0; i < count; i++) {
        if (nextCause(now(), SEEK_TIMEOUT, at) != 1) return 0;
        *place = sectorPlace();
        if (!*place) return 0;
    }
    return 1;
}

static void sample(uint8_t mode, unsigned count, unsigned delay, unsigned flags) {
    uint8_t msf[3];
    uint32_t last = 0, first, second, at, sent, done, again, next;
    unsigned extra = 0;
    toMsf(PLACE, msf);
    if (!command(CDL_PAUSE, 0, 0) || !expect(2, SEEK_TIMEOUT)) goto failed;
    if (!command(CDL_SETMODE, &mode, 1) || !command(CDL_SETLOC, msf, 3)) goto failed;
    if (flags & LOADER) {
        if (!command(CDL_SEEKL, 0, 0) || !expect(2, SEEK_TIMEOUT) || !command(CDL_SETMODE, &mode, 1)) goto failed;
    }
    if (!command(CDL_READN, 0, 0) || !sectors(count, &last, &at)) goto failed;
    while (now() - at < delay * TICKS_PER_MS / 1000u);
    sent = now();
    write(CDL_PAUSE, 0, 0);
    while (1) {
        uint8_t c = nextCause(sent, SEEK_TIMEOUT, &done);
        if (c == 2) break;
        if (c == 1) {
            last = sectorPlace();
            if (!last) goto failed;
            extra++;
        } else if (c != 3) {
            goto failed;
        }
    }
    if (flags & IDLE) waitTicks(100 * TICKS_PER_MS);
    if ((flags & LOADER) && !command(CDL_SETMODE, &mode, 1)) goto failed;
    waitTicks(TICKS_PER_MS / 2);
    again = now();
    write(CDL_READN, 0, 0);
    if (!expect(3, ANSWER_TIMEOUT) || !sectors(1, &first, &at) || !sectors(1, &second, &next)) goto failed;
    ramsyscall_printf(" %d(+%u, %u %u)", (int)(first - last), second - first, toUs(done - sent), toUs(at - again));
    if (extra) ramsyscall_printf("[%u late]", extra);
    return;
failed:
    ramsyscall_printf(" failed");
}

static void arm(const char* name, unsigned flags) {
    static const uint8_t counts[] = {1, 2, 3, 4, 6, 12};
    static const uint8_t modes[] = {0x20, 0xa0};
    for (unsigned m = 0; m < 2; m++) {
        for (unsigned c = 0; c < sizeof(counts); c++) {
            ramsyscall_printf("%s mode %02x, %u:", name, modes[m], counts[c]);
            for (unsigned i = 0; i < NSAMPLES; i++) sample(modes[m], counts[c], 300, flags);
            ramsyscall_printf("\n");
        }
    }
}

// The next sector is due after 13333 us at single speed, 6667 us at double.
static void late(unsigned count) {
    static const uint16_t delays[2][7] = {{1500, 3000, 4500, 6000, 8000, 10000, 12000},
                                          {750, 1500, 2250, 3000, 4000, 5000, 6000}};
    static const uint8_t modes[] = {0x20, 0xa0};
    for (unsigned m = 0; m < 2; m++) {
        for (unsigned d = 0; d < 7; d++) {
            ramsyscall_printf("LATE mode %02x, %u, %u us:", modes[m], count, delays[m][d]);
            for (unsigned i = 0; i < NSAMPLES; i++) sample(modes[m], count, delays[m][d], 0);
            ramsyscall_printf("\n");
        }
    }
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
    ramsyscall_printf("CDPAUSERESUME-START\n");
    command(CDL_INIT, 0, 0);
    expect(2, SEEK_TIMEOUT);

    arm("PLAIN", 0);
    arm("IDLE", IDLE);
    arm("LOADER", LOADER);
    late(1);
    late(2);
    late(6);

    command(CDL_INIT, 0, 0);
    expect(2, SEEK_TIMEOUT);
    ramsyscall_printf("CDPAUSERESUME-DONE\n");
    __asm__ volatile("mtc0 %0, $12; nop; nop" : : "r"(sr));
    return 0;
}
