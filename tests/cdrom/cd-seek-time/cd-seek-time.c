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
 * How long the drive takes to move its head, per console.
 *
 * SEEKP: SeekP there and back, INT3 to INT2, over ten distances from three
 * places on the disc (near the hub, middle, near the rim), at both speeds.
 * READ: Setloc and ReadN over the same distances inside the data track, INT3
 * to the first INT1, and from there to the second one.
 * TURN: Setloc and ReadN right after the last sector of a read that is still
 * running, to a sector up to 40 before or after that one, near the hub and at
 * 160000, from the INT1 of the last sector to the first INT1.
 * PAUSE: ReadN, Pause after n sectors, INT3 to INT2 of the Pause.
 *
 * The head rests for a pseudo-random 10 to 160 ms before every SeekP and before
 * the ReadN of READ, more than a turn of the disc near the hub, so these samples
 * see the disc at every angle. TURN and PAUSE have no rest: they always come right
 * after a sector. Every sample is printed, in microseconds; a sample whose acknowledge
 * or answer was another cause is printed as e and the cause, a missing one as -.
 * Needs the test disc.
 * Takes about 12 minutes. Probe only: no verdict, exits 0.
 */

#include <stdint.h>

#include "common/hardware/cdrom.h"
#include "common/hardware/hwregs.h"
#include "common/syscalls/syscalls.h"

#define T2_VALUE (*(volatile uint32_t *)0xbf801120)
#define T2_MODE (*(volatile uint32_t *)0xbf801124)

#define NSAMPLES 4
#define TURN_RUN 50         // sectors before the jump of a TURN row, more than it goes back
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

static uint32_t s_lfsr = 0xace1u;
static uint32_t rnd(void) {
    // Eight steps, so that one value says little about the next.
    for (unsigned i = 0; i < 8; i++) s_lfsr = (s_lfsr >> 1) ^ (-(s_lfsr & 1u) & 0xb400u);
    return s_lfsr;
}

// 8 / 33.8688 MHz = 0.23621 us. Good for 85 s.
static unsigned toUs(uint32_t ticks) {
    return (ticks / 1000u) * 236u + (ticks / 1000u) * 21u / 100u + (ticks % 1000u) * 236u / 1000u;
}

// The next cause, acknowledged and its response dropped; 0 on timeout.
static uint8_t nextCause(uint32_t timeout, uint32_t *at) {
    uint32_t t0 = now(), t;
    uint8_t c;
    CDROM_REG0_UC = 1;
    do {
        c = CDROM_REG3_UC & 7;
        t = now();
    } while (!c && (t - t0 < timeout));
    if (at) *at = t;
    while (CDROM_REG0_UC & 0x20) (void)CDROM_REG1_UC;
    CDROM_REG0_UC = 1;
    CDROM_REG3_UC = 0x1f;
    return c;
}

static void send(uint8_t cmd, const uint8_t *params, unsigned count) {
    // The drive wants a moment between an acknowledge and the next command.
    waitTicks(TICKS_PER_MS / 2);
    CDROM_REG0_UC = 0;
    for (unsigned i = 0; i < count; i++) CDROM_REG2_UC = params[i];
    CDROM_REG1_UC = cmd;
}

// The cause that acknowledges the command just sent, 3 if all is well, 0 if none
// came. Sectors still on their way are skipped.
static uint8_t acknowledge(uint32_t *at) {
    for (unsigned i = 0; i < 8; i++) {
        uint8_t c = nextCause(ANSWER_TIMEOUT, at);
        if (c != 1) return c;
    }
    return 0;
}

static uint8_t bcd(unsigned v) { return ((v / 10) << 4) | (v % 10); }

// `at` counts from 00:00:00.
static uint8_t setLoc(uint32_t at) {
    uint8_t msf[3] = {bcd(at / 4500), bcd(at / 75 % 60), bcd(at % 75)};
    send(CDL_SETLOC, msf, 3);
    return acknowledge(0);
}

static uint8_t setMode(uint8_t mode) {
    send(CDL_SETMODE, &mode, 1);
    return acknowledge(0);
}

static uint8_t completeCause(uint32_t timeout, uint32_t *at) {
    uint8_t c;
    unsigned skipped = 0;
    while ((c = nextCause(timeout, at)) == 1 && ++skipped < 16);
    return c;
}

typedef struct {
    uint32_t ticks;
    uint8_t cause;  // of the answer, 0 if none came
} Sample;

static void rest(void) { waitTicks((10u + rnd() % 150u) * TICKS_PER_MS); }

static Sample seekP(uint32_t to) {
    Sample s = {0, 0};
    uint32_t t0, t1;
    if ((s.cause = setLoc(to)) != 3) return s;
    rest();
    send(CDL_SEEKP, 0, 0);
    if ((s.cause = acknowledge(&t0)) != 3) return s;
    s.cause = completeCause(SEEK_TIMEOUT, &t1);
    s.ticks = t1 - t0;
    return s;
}

static Sample pauseNow(void) {
    Sample s = {0, 0};
    uint32_t t0, t1;
    send(CDL_PAUSE, 0, 0);
    if ((s.cause = acknowledge(&t0)) != 3) return s;
    s.cause = completeCause(SEEK_TIMEOUT, &t1);
    s.ticks = t1 - t0;
    return s;
}

static void print(const Sample *s, uint8_t wanted) {
    if (s->cause == wanted && s->ticks)
        ramsyscall_printf(" %u", toUs(s->ticks));
    else if (s->cause)
        ramsyscall_printf(" e%u", s->cause);
    else
        ramsyscall_printf(" -");
}

static void row(const char *label, const Sample *s, uint8_t wanted) {
    ramsyscall_printf(" %s", label);
    for (unsigned i = 0; i < NSAMPLES; i++) print(&s[i], wanted);
}

static const uint32_t c_distances[] = {1, 3, 20, 150, 400, 1200, 4000, 12000, 40000, 100000};
#define NDISTANCES (sizeof(c_distances) / sizeof(c_distances[0]))

static void seekArms(int speed) {
    // 00:12:00, 30:00:00 and 45:00:00: the furthest seek ends at 67:13:25.
    static const uint32_t places[] = {900, 135000, 202500};
    for (unsigned p = 0; p < 3; p++) {
        for (unsigned d = 0; d < NDISTANCES; d++) {
            Sample out[NSAMPLES], back[NSAMPLES];
            seekP(places[p]);
            for (unsigned i = 0; i < NSAMPLES; i++) {
                out[i] = seekP(places[p] + c_distances[d]);
                back[i] = seekP(places[p]);
            }
            ramsyscall_printf("SEEKP %ux from %u by %u:", speed, places[p], c_distances[d]);
            row("out", out, 2);
            row("back", back, 2);
            ramsyscall_printf("\n");
        }
    }
}

static void readArms(int speed) {
    static const uint32_t places[] = {900};
    for (unsigned p = 0; p < 1; p++) {
        for (unsigned d = 0; d < NDISTANCES; d++) {
            Sample first[NSAMPLES], second[NSAMPLES];
            for (unsigned i = 0; i < NSAMPLES; i++) {
                uint32_t t0, t1 = 0, t2 = 0;
                first[i].cause = second[i].cause = 0;
                seekP(places[p]);
                if ((first[i].cause = setLoc(places[p] + c_distances[d])) != 3) continue;
                rest();
                send(CDL_READN, 0, 0);
                if ((first[i].cause = acknowledge(&t0)) != 3) continue;
                first[i].cause = nextCause(SEEK_TIMEOUT, &t1);
                first[i].ticks = t1 - t0;
                if (first[i].cause != 1) continue;
                second[i].cause = nextCause(ANSWER_TIMEOUT, &t2);
                second[i].ticks = t2 - t1;
                pauseNow();
            }
            ramsyscall_printf("READ %ux from %u by %u:", speed, places[p], c_distances[d]);
            row("first", first, 1);
            row("second", second, 1);
            ramsyscall_printf("\n");
        }
    }
}

// A read from `distance` sectors after the last sector of a read that is running,
// from the INT1 of that last sector to the INT1 of the new one.
static Sample turn(uint32_t from, int distance) {
    Sample s = {0, 0};
    uint32_t t0 = 0, t1;
    if ((s.cause = setLoc(from)) != 3) return s;
    send(CDL_READN, 0, 0);
    if ((s.cause = acknowledge(0)) != 3) return s;
    for (unsigned got = 0; got < TURN_RUN; got++) {
        if ((s.cause = nextCause(SEEK_TIMEOUT, &t0)) != 1) return s;
    }
    if ((s.cause = setLoc(from + TURN_RUN - 1 + distance)) != 3) return s;
    send(CDL_READN, 0, 0);
    if ((s.cause = acknowledge(0)) != 3) return s;
    s.cause = nextCause(SEEK_TIMEOUT, &t1);
    s.ticks = t1 - t0;
    pauseNow();
    return s;
}

static void turnArms(int speed) {
    static const uint32_t places[] = {900, 160000};
    static const int8_t distances[] = {-40, -20, -16, -12, -10, -9, -8, -7, -6, -5, -4, -3, -2, -1, 0,
                                       1,   2,   3,   4,   5,   6,  7,  8,  9,  10, 12, 16, 20, 40};
    for (unsigned p = 0; p < 2; p++) {
        for (unsigned d = 0; d < sizeof(distances); d++) {
            Sample s[NSAMPLES];
            for (unsigned i = 0; i < NSAMPLES; i++) s[i] = turn(places[p], distances[d]);
            ramsyscall_printf("TURN %ux at %u", speed, places[p]);
            ramsyscall_printf(" by %d:", distances[d]);
            row("first", s, 1);
            ramsyscall_printf("\n");
        }
    }
}

static void pauseArms(int speed) {
    static const uint32_t places[] = {900, 160000};
    static const uint8_t counts[] = {1, 2, 3, 5, 10, 30};
    for (unsigned p = 0; p < 2; p++) {
        for (unsigned n = 0; n < sizeof(counts); n++) {
            Sample s[NSAMPLES];
            for (unsigned i = 0; i < NSAMPLES; i++) {
                unsigned got = 0;
                s[i].ticks = 0;
                if ((s[i].cause = setLoc(places[p])) != 3) continue;
                send(CDL_READN, 0, 0);
                if ((s[i].cause = acknowledge(0)) != 3) continue;
                while (got < counts[n] && (s[i].cause = nextCause(SEEK_TIMEOUT, 0)) == 1) got++;
                Sample r = pauseNow();
                if (got == counts[n]) s[i] = r;
            }
            ramsyscall_printf("PAUSE %ux at %u", speed, places[p]);
            ramsyscall_printf(" after %u:", counts[n]);
            row("done", s, 2);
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
    ramsyscall_printf("CDSEEK-START\n");
    send(CDL_INIT, 0, 0);
    acknowledge(0);
    completeCause(SEEK_TIMEOUT, 0);
    for (int speed = 1; speed <= 2; speed++) {
        setMode(speed == 2 ? 0x80 : 0x00);
        // Up to speed before anything is timed.
        seekP(900);
        waitTicks(2000u * TICKS_PER_MS);
        pauseArms(speed);
        readArms(speed);
        turnArms(speed);
        seekArms(speed);
    }
    send(CDL_INIT, 0, 0);
    acknowledge(0);
    completeCause(SEEK_TIMEOUT, 0);
    ramsyscall_printf("CDSEEK-DONE\n");
    __asm__ volatile("mtc0 %0, $12; nop; nop" : : "r"(sr));
    return 0;
}
