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

#include <stdint.h>

#include "common/hardware/counters.h"
#include "common/hardware/gpu.h"
#include "common/hardware/hwregs.h"
#include "common/syscalls/syscalls.h"

static inline volatile struct Counter* referenceFor(int n) { return &COUNTERS[n == 2 ? 0 : 2]; }

/* What a polling loop saw of timer n over `cycles` system clock cycles. */
struct Seen {
    uint32_t irqs;        /* rising edges of its I_STAT bit */
    uint32_t targets;     /* MODE reads with bit 11 set. A lower bound: a hit during the read is lost. */
    uint32_t laps;        /* times COUNT went down, by a target reset or a wrap */
    uint32_t low, high;   /* MODE reads with bit 10 clear, set */
    uint32_t otherTimers; /* I_STAT bits 4-6 that belong to the other two timers */
    uint32_t irqsLow;     /* interrupts with MODE bit 10 clear in the read right after */
    uint32_t firstAt;     /* cycles from the start to the first interrupt, */
    uint32_t lastAt;      /* and to the last one */
};

static struct Seen watchTimer(int n, uint32_t cycles) {
    volatile struct Counter *t = &COUNTERS[n], *ref = referenceFor(n);
    struct Seen s = {0, 0, 0, 0, 0, 0, 0, 0, 0};
    uint32_t bit = 0x10 << n, elapsed = 0;
    uint16_t last = ref->value, count = t->value;
    while (elapsed < cycles) {
        uint32_t stat = IREG;
        if (stat & bit) {
            IREG = ~bit;
            if (s.irqs++ == 0) s.firstAt = elapsed;
            s.lastAt = elapsed;
        }
        s.otherTimers |= stat & 0x70 & ~bit;
        uint16_t mode = t->mode;
        if (mode & TM_HIT_TARGET) s.targets++;
        if (mode & TM_IRQ_REQUEST) {
            s.high++;
        } else {
            s.low++;
            if (stat & bit) s.irqsLow++;
        }
        uint16_t c = t->value, now = ref->value;
        if (c < count) s.laps++;
        count = c;
        elapsed += (uint16_t)(now - last);
        last = now;
    }
    return s;
}

static void startTimer(int n, uint16_t target, uint16_t mode) {
    for (int i = 0; i < 3; i++) COUNTERS[i].mode = 0;
    COUNTERS[n].target = target;
    COUNTERS[n].mode = mode;
    (void)COUNTERS[n].mode;
    IREG = 0;
}

static struct Seen runTimer(const char* name, int n, uint16_t target, uint16_t mode, uint32_t cycles) {
    startTimer(n, target, mode);
    struct Seen s = watchTimer(n, cycles);
    ramsyscall_printf("OBS %s T%d mode=%02x irqs=%d targets=%d laps=%d low=%d high=%d other=%02x irqs-low=%d first=%d last=%d\n",
                      name, n, mode, s.irqs, s.targets, s.laps, s.low, s.high, s.otherTimers, s.irqsLow, s.firstAt,
                      s.lastAt);
    return s;
}

/* Cycles from one interrupt to the next, to the nearest cycle. The polling error is shared by all of them. */
static uint32_t irqPeriod(const struct Seen* s) {
    uint32_t gaps = s->irqs - 1;
    return s->irqs < 2 ? 0 : (s->lastAt - s->firstAt + gaps / 2) / gaps;
}

/* One character per reading, for the OBS lines. */
static char digit(uint32_t v) { return v < 16 ? "0123456789abcdef"[v] : '?'; }

/*
 * Cycle-exact reads. The sequence is generated so the number of nops between
 * the store and the load can vary, and it loops once so the measured pass runs
 * from the i-cache. One nop is one cycle; the first one after a store is
 * absorbed, so 0 and 1 nops read the same cycle.
 */
static uint32_t s_code[128];
static uint32_t* s_pc;

enum { REG_COUNT = 0, REG_MODE = 4, REG_TARGET = 8 };

static void emit(uint32_t op) { *s_pc++ = op; }
static void emitNops(int n) {
    while (n-- > 0) emit(0);
}
static void emitStore(int rt, int reg) { emit(0xa4800000 | (rt << 16) | reg); } /* sh rt, reg($a0) */

/*
 * MODE = `mode` with the target already set, then, if writeReg is not
 * negative, 32 nops and `value` stored there, then `nops` nops and a halfword
 * read of readReg.
 */
static uint16_t readAfter(int n, uint16_t target, uint16_t mode, int writeReg, uint16_t value, int nops, int readReg) {
    s_pc = s_code;
    emit(0x24080002); /* li $t0, 2 */
    uint32_t* loop = s_pc;
    emitStore(7, REG_TARGET);
    emitStore(5, REG_MODE);
    emitNops(24);
    emitStore(5, REG_MODE);
    if (writeReg >= 0) {
        emitNops(32);
        emitStore(6, writeReg);
    }
    emitNops(nops);
    emit(0x94820000 | readReg); /* lhu $v0, readReg($a0) */
    emitNops(2);
    emit(0x2508ffff);                                  /* addiu $t0, -1 */
    emit(0x15000000 | ((loop - (s_pc + 1)) & 0xffff)); /* bnez $t0, loop */
    emit(0);
    emit(0x03e00008); /* jr $ra */
    emit(0);
    syscall_flushCache();
    uint32_t v = ((uint32_t (*)(volatile struct Counter*, uint32_t, uint32_t, uint32_t))s_code)(&COUNTERS[n], mode,
                                                                                                value, target);
    COUNTERS[n].mode = 0;
    return v;
}

/*
 * A gated timer (0 against the hblank tick of timer 1, 1 against I_STAT bit 0),
 * on the system clock: from the MODE write to the first blanking, through that
 * blanking, and then over some whole periods from one start of blanking to the
 * next. Times are cycles after the start of the first blanking.
 */
#define PERIODS 4
struct Gate {
    uint32_t preTime;  /* cycles from the MODE write to the first start of blanking */
    uint32_t preCount; /* how far the timer counted in that time */
    uint32_t preStill; /* the same up to the last poll that is sure to be before blanking */
    uint32_t stillAt;  /* first time the count stood still */
    uint32_t resumeAt; /* first time after that it was counting */
    uint32_t dropAt;   /* first time the count went down */
    uint16_t early;    /* count just after the start of blanking */
    uint16_t before;   /* last count before the drop */
    uint16_t after;    /* largest count from the drop on */
    struct {
        uint32_t cycles;  /* length of the period */
        uint32_t counted; /* how far the timer counted in it */
        uint32_t drops;   /* how often the count went down, wraps not included */
    } period[PERIODS];
};

#define NEVER 0xffffffffu

static int blankTick(int n, uint16_t* lastLine) {
    if (n == 1) {
        if (!(IREG & 1)) return 0;
        IREG = ~1u;
        return 1;
    }
    uint16_t line = COUNTERS[1].value;
    int ticked = line != *lastLine;
    *lastLine = line;
    return ticked;
}

static int isDrop(uint16_t prev, uint16_t c) { return c < prev && !(prev > 0xff00 && c < 0x100); }

static int waitBlank(int n, uint16_t* lastLine) {
    for (uint32_t spins = 0; spins < 1000000; spins++) {
        if (blankTick(n, lastLine)) return 1;
    }
    return 0;
}

/* The last pair of readings, carried from one stretch to the next so that no cycle goes missing in between. */
struct Reading {
    uint16_t now;   /* system clock, timer 2 */
    uint16_t count; /* the gated timer */
};

/*
 * Counts up to the poll that sees the next start of blanking. COUNT is read
 * before the tick, so every poll but the last one belongs to the time before
 * blanking: *still is how far the timer got up to there. Returns 0 if no
 * blanking comes.
 */
static int countToBlank(int n, uint16_t* lastLine, struct Reading* r, uint32_t* cycles, uint32_t* counted,
                        uint32_t* drops, uint32_t* still) {
    volatile struct Counter* t = &COUNTERS[n];
    uint16_t last = r->now, prev = r->count;
    uint32_t at = 0, sum = 0, down = 0, before = 0;
    int ticked = 0;
    while (!ticked && at < 2000000) {
        before = sum;
        uint16_t c = t->value, now = COUNTERS[2].value;
        ticked = blankTick(n, lastLine);
        at += (uint16_t)(now - last);
        last = now;
        if (isDrop(prev, c)) {
            down++;
            sum += c;
        } else {
            sum += (uint16_t)(c - prev);
        }
        prev = c;
    }
    r->now = last;
    r->count = prev;
    *cycles = at;
    *counted = sum;
    *drops = down;
    *still = before;
    return ticked;
}

/* The mode is written outside blanking. Returns 0 if blanking never comes. */
static int watchGate(int n, uint16_t mode, uint32_t until, struct Gate* g) {
    volatile struct Counter* t = &COUNTERS[n];
    uint16_t line = 0;
    if (n == 0) {
        COUNTERS[1].target = 0xffff;
        COUNTERS[1].mode = TM_CLK_EXTERNAL;
    }
    COUNTERS[2].target = 0xffff;
    COUNTERS[2].mode = 0;
    t->target = 0xffff;
    IREG = 0;
    /* pass 0 warms the i-cache on the same path */
    for (int pass = 0; pass < 2; pass++) {
        g->stillAt = g->resumeAt = g->dropAt = NEVER;
        g->after = 0;
        t->mode = 0;
        blankTick(n, &line);
        if (!waitBlank(n, &line)) return 0;
        /* clear of this blanking period: two thirds of a line, or most of a field */
        if (n == 0) {
            for (uint16_t from = COUNTERS[2].value; (uint16_t)(COUNTERS[2].value - from) < 1700;) {
            }
        } else {
            uint32_t waited = 0;
            uint16_t last = COUNTERS[2].value;
            while (waited < 450000) {
                uint16_t now = COUNTERS[2].value;
                waited += (uint16_t)(now - last);
                last = now;
            }
        }
        blankTick(n, &line);
        uint32_t drops, still;
        struct Reading r = {COUNTERS[2].value, 0};
        t->mode = mode;
        if (!countToBlank(n, &line, &r, &g->preTime, &g->preCount, &drops, &g->preStill)) return 0;
        uint32_t at = 0;
        uint16_t last = r.now, prev = t->value;
        g->early = g->before = prev;
        while (at < until) {
            uint16_t now = COUNTERS[2].value, c = t->value;
            at += (uint16_t)(now - last);
            last = now;
            if (g->dropAt == NEVER && isDrop(prev, c)) {
                g->dropAt = at;
                g->before = prev;
            } else if (c == prev && g->stillAt == NEVER) {
                g->stillAt = at;
            } else if (c > prev && g->stillAt != NEVER && g->resumeAt == NEVER) {
                g->resumeAt = at;
            }
            if (g->dropAt != NEVER && c > g->after) g->after = c;
            prev = c;
        }
        uint32_t cycles, counted;
        r.now = last;
        r.count = prev;
        if (!countToBlank(n, &line, &r, &cycles, &counted, &drops, &still)) return 0;
        for (int i = 0; i < PERIODS; i++) {
            if (!countToBlank(n, &line, &r, &g->period[i].cycles, &g->period[i].counted, &g->period[i].drops, &still)) {
                return 0;
            }
        }
    }
    t->mode = 0;
    return 1;
}

static void setVideo(uint32_t x1, uint32_t x2, uint32_t y1, uint32_t y2) {
    GPU_STATUS = 0x08000001; /* NTSC, 320 wide, 240 lines */
    GPU_STATUS = 0x06000000 | x1 | (x2 << 12);
    setVerticalRange(y1, y2);
    /* let a field with the new ranges begin */
    for (int i = 0; i < 2; i++) {
        IREG = ~1u;
        for (int spins = 0; spins < 1000000 && !(IREG & 1); spins++) {
        }
    }
}
