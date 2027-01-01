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
 * What still arrives when a command is sent in the middle of a read.
 *
 * ReadN runs at double speed in mode A0h. After 20 sectors in a row, and a
 * chosen time after the last of them, one command goes out: none (to compare
 * with), GetStat, Setloc, or Setmode with the same mode, with XA sound on, or
 * at the other speed. CHAIN sends Setmode, GetStat, Setloc and ReadN, each
 * as soon as the one before is acknowledged: a game's loader does that to go
 * from one file to the next without a Pause. SETLOC SEEKL and SETLOC SEEKP
 * leave the read with a seek, as Sentient does.
 *
 * Then every cause is noted with its time in microseconds, counted from the
 * last sector before the command. Sectors are printed as s, their distance on
 * the disc from that last sector (from the header they deliver, s? if no data
 * came) and the time: s+1@6667. Other causes are printed as i3@1300.
 *
 * Needs the test disc. Takes about a minute. Probe only: no verdict, exits 0.
 */

#include "cd-probe.h"

#define NSAMPLES 3
#define NEVENTS 10
#define WARMUP 20
#define WINDOW (1500u * TICKS_PER_MS)

#define PLACE 900u         // 00:12:00
#define OTHER_PLACE 1500u  // 00:20:00

typedef struct {
    uint32_t ticks, place;
    uint8_t cause;
} Event;

typedef struct {
    uint8_t cmd, params[3], count;
} Command;

// Returns how many events came, or -1 if the read did not start.
static int sample(const Command *cmds, unsigned ncmds, uint32_t delay, uint32_t *last, Event *events) {
    static const uint8_t mode = 0xa0;
    uint8_t msf[3];
    uint32_t t0 = 0;
    unsigned sent = 0, count = 0;
    toMsf(PLACE, msf);
    if (!command(CDL_PAUSE, 0, 0) || !expect(2, SEEK_TIMEOUT)) return -1;
    if (!command(CDL_SETMODE, &mode, 1) || !command(CDL_SETLOC, msf, 3) || !command(CDL_READN, 0, 0)) return -1;
    for (unsigned i = 0; i < WARMUP; i++) {
        if (nextCause(now(), SEEK_TIMEOUT, &t0) != 1) return -1;
        *last = sectorPlace();
    }
    if (!*last) return -1;
    if (ncmds) {
        while (now() - t0 < delay);
        write(cmds[0].cmd, cmds[0].params, cmds[0].count);
        sent = 1;
    }
    while (count < NEVENTS) {
        Event *e = &events[count];
        uint32_t t;
        e->cause = nextCause(t0, WINDOW, &t);
        if (!e->cause) break;
        e->ticks = t - t0;
        e->place = 0;
        if (e->cause == 1) e->place = sectorPlace();
        count++;
        if (e->cause == 3 && sent < ncmds) {
            write(cmds[sent].cmd, cmds[sent].params, cmds[sent].count);
            sent++;
        }
    }
    return count;
}

static void arm(const char *name, const Command *cmds, unsigned ncmds) {
    // In microseconds after a sector; the next one is due at 6667.
    static const uint16_t delays[] = {300, 2000, 4000, 5500, 6300};
    for (unsigned d = 0; d < (ncmds ? sizeof(delays) / sizeof(delays[0]) : 1); d++) {
        for (unsigned i = 0; i < NSAMPLES; i++) {
            Event events[NEVENTS];
            uint32_t last = 0;
            int n = sample(cmds, ncmds, delays[d] * TICKS_PER_MS / 1000u, &last, events);
            ramsyscall_printf("%s at %u:", name, ncmds ? delays[d] : 0);
            if (n < 0) ramsyscall_printf(" no read");
            for (int k = 0; k < n; k++) {
                const Event *e = &events[k];
                if (e->cause != 1)
                    ramsyscall_printf(" i%u", e->cause);
                else if (!e->place)
                    ramsyscall_printf(" s?");
                else if (e->place >= last)
                    ramsyscall_printf(" s+%u", e->place - last);
                else
                    ramsyscall_printf(" s-%u", last - e->place);
                ramsyscall_printf("@%u", toUs(e->ticks));
            }
            ramsyscall_printf("\n");
        }
    }
}

int main(void) {
    probeStart();
    ramsyscall_printf("CDSETMODE-START\n");

    Command nop = {CDL_NOP, {0}, 0};
    Command setloc = {CDL_SETLOC, {0}, 3};
    Command same = {CDL_SETMODE, {0xa0}, 1};
    Command bits = {CDL_SETMODE, {0xe0}, 1};
    Command speed = {CDL_SETMODE, {0x20}, 1};
    toMsf(OTHER_PLACE, setloc.params);
    Command chain[4] = {same, nop, setloc, {CDL_READN, {0}, 0}};
    arm("NONE", 0, 0);
    arm("GETSTAT", &nop, 1);
    arm("SETLOC", &setloc, 1);
    arm("SETMODE a0", &same, 1);
    arm("SETMODE e0", &bits, 1);
    arm("SETMODE 20", &speed, 1);
    arm("CHAIN", chain, 4);
    Command seekl[2] = {setloc, {CDL_SEEKL, {0}, 0}};
    Command seekp[2] = {setloc, {CDL_SEEKP, {0}, 0}};
    arm("SETLOC SEEKL", seekl, 2);
    arm("SETLOC SEEKP", seekp, 2);

    probeEnd();
    ramsyscall_printf("CDSETMODE-DONE\n");
    return 0;
}
