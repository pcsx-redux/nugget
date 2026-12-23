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

// How long a GTE command goes on reading its inputs, with the code in the
// i-cache:
//
//   cop2 CMD; nop x N; mtc2/ctc2 value, reg
//
// N is the smallest number of instructions from which on the write neither
// changes a result nor gets lost. The programs in tests/gte/latency* are straight
// code much larger than the i-cache. Line fills fall between the command and the
// write there, and N comes out too small.
//
// Each sequence is a routine made at run time that sets all GTE registers, does
// the sequence and reads the results, twice, within less than 4 KiB. The second
// pass runs from the i-cache. Root counter 2 is read before the command and after
// the write: every run has to take exactly N cycles more than the one with N=0.
//
// Every register half has its own cell. The scenes have no zeros and don't
// saturate. Before a cell is measured, writing the value ahead of the command
// has to change the result of every vertex that uses the register.
//
// Each cell runs with three scenes, and with the SXY and color FIFOs at three
// different positions.

#include "common/hardware/cop2.h"
#include "common/syscalls/syscalls.h"

// The longest command takes 44 cycles.
#define NMAX 44
#define NLATE 64
#define SCENES 3
#define AMAX 4
#define PAGE_WORDS 1024

// The control registers follow the data registers.
#define CTRL(r) (32 + (r))
#define IR0 8
#define IR1 9
#define MAC1 25
#define FLAG CTRL(31)

typedef void (*Routine)(const uint32_t* in, uint32_t value, uint32_t* out, uint32_t* cycles, const uint32_t* cell,
                        int passes);

// One i-cache sized page for each N, one for the late write, one for the early.
#define LATE (NMAX + 1)
#define EARLY (NMAX + 2)
static uint32_t s_code[NMAX + 3][PAGE_WORDS] __attribute__((aligned(4096)));
static uint32_t* s_write[NMAX + 3];
static uint32_t s_in[64];
static uint32_t s_ram;
static int s_bad;

enum Kind { NONE, SCALAR, PAIR, COLOR };
static enum Kind s_kind[64];
static uint32_t s_delta[64];

static const char* const s_names[64] = {
    "VXY0",     "VZ0",      "VXY1",     "VZ1",  "VXY2",   "VZ2",    "RGBC",   "OTZ",    "IR0",    "IR1",    "IR2",
    "IR3",      "SXY0",     "SXY1",     "SXY2", "SXYP",   "SZ0",    "SZ1",    "SZ2",    "SZ3",    "RGB0",   "RGB1",
    "RGB2",     "RES1",     "MAC0",     "MAC1", "MAC2",   "MAC3",   "IRGB",   "ORGB",   "LZCS",   "LZCR",   "RT11RT12",
    "RT13RT21", "RT22RT23", "RT31RT32", "RT33", "TRX",    "TRY",    "TRZ",    "L11L12", "L13L21", "L22L23", "L31L32",
    "L33",      "RBK",      "GBK",      "BBK",  "LR1LR2", "LR3LG1", "LG2LG3", "LB1LB2", "LB3",    "RFC",    "GFC",
    "BFC",      "OFX",      "OFY",      "H",    "DQA",    "DQB",    "ZSF3",   "ZSF4",   "FLAG"};

#include "cells.h"

static uint32_t s_random;
static uint32_t random(uint32_t low, uint32_t high) {
    s_random ^= s_random << 13;
    s_random ^= s_random >> 17;
    s_random ^= s_random << 5;
    return low + s_random % (high - low + 1);
}

// The register, and by how much the second value is higher.
static void set(int reg, enum Kind kind, uint32_t low, uint32_t high, uint32_t delta) {
    uint32_t v = random(low, high);
    if (kind != SCALAR) v |= random(low, high) << (kind == PAIR ? 16 : 8);
    if (kind == COLOR) v |= random(low, high) << 16 | random(0x20, 0x3f) << 24;
    s_in[reg] = v;
    s_kind[reg] = kind;
    s_delta[reg] = delta;
}

static void setScene(int scene) {
    int i;
    s_random = (scene + 1) * 0x9e3779b9u + 12345;
    for (i = 0; i < 6; i += 2) {
        set(i, PAIR, 0x400, 0x800, 0x300);
        set(i + 1, SCALAR, 0x400, 0x800, 0x300);
    }
    set(6, COLOR, 0x60, 0xa0, 0x50);
    set(IR0, SCALAR, 0x400, 0x900, 0x500);
    for (i = 9; i < 12; i++) set(i, SCALAR, 0x300, 0x900, 0x500);
    for (i = 12; i < 15; i++) set(i, PAIR, 10, 300, 100);
    for (i = 16; i < 20; i++) set(i, SCALAR, 0x800, 0x1800, 0x900);
    for (i = 20; i < 23; i++) set(i, COLOR, 0x60, 0xa0, 0x50);
    for (i = 25; i < 28; i++) set(i, SCALAR, 0x100, 0x700, 0x500);
    // The rotation, light and light color matrices.
    for (i = CTRL(0); i < CTRL(24); i += 8) {
        int j;
        for (j = 0; j < 4; j++) set(i + j, PAIR, 0x200, 0x600, 0x500);
        set(i + 4, SCALAR, 0x200, 0x600, 0x500);
    }
    set(CTRL(5), SCALAR, 0x80, 0x300, 0x200);
    set(CTRL(6), SCALAR, 0x80, 0x300, 0x200);
    set(CTRL(7), SCALAR, 0x1800, 0x2000, 0x900);
    for (i = 13; i < 16; i++) set(CTRL(i), SCALAR, 0x80, 0x200, 0x180);
    for (i = 21; i < 24; i++) set(CTRL(i), SCALAR, 0x600, 0xc00, 0x400);
    set(CTRL(24), SCALAR, 100 << 16, 200 << 16, 0x300000);
    set(CTRL(25), SCALAR, 100 << 16, 200 << 16, 0x300000);
    set(CTRL(26), SCALAR, 0x280, 0x380, 0x180);
    set(CTRL(27), SCALAR, 0x100, 0x200, 0x200);
    set(CTRL(28), SCALAR, 0x100000, 0x300000, 0x300000);
    set(CTRL(29), SCALAR, 0x200, 0x500, 0x300);
    set(CTRL(30), SCALAR, 0x200, 0x500, 0x300);
}

// The second value. Half 0 is the lower half, or the color of a color register,
// half 1 is the upper half, or the CODE byte. Half 2 is both.
static uint32_t changed(int reg, int half) {
    uint32_t v = s_in[reg];
    uint32_t d = s_delta[reg];
    if (s_kind[reg] == SCALAR) return v + d;
    if (s_kind[reg] == PAIR) return v + (half != 1 ? d : 0) + (half != 0 ? d << 16 : 0);
    return v + (half != 1 ? d * 0x010101 : 0) + (half != 0 ? 0x10000000 : 0);
}

static uint32_t rd(int reg) { return (uint32_t)(reg & 31) << 11; }
static uint32_t move(int reg) { return (reg < 32 ? 0x48890000 : 0x48c90000) | rd(reg); }  // mtc2/ctc2 $t1, reg
static uint32_t load(int reg) { return 0xcb200000 | (uint32_t)reg << 16; }                // lwc2 reg, 0($t9)

static uint32_t* s_out;
static void emit(uint32_t code) { *s_out++ = code; }
static void nops(int count) {
    while (count-- > 0) emit(0);
}

// The page with n nops between the command and the write. The command is at word
// `align` of a cache line, right behind an NCLIP if `busy` is set. With a gap
// that is not negative, the write is that many instructions before the command.
static void makePage(int page, uint32_t command, int n, int align, int busy, int gap) {
    uint32_t* loop;
    int early = gap >= 0;
    int i;
    s_out = s_code[page];
    emit(0x00a04821);  // move  $t1, $a1
    emit(0x8fb90010);  // lw    $t9, 16($sp)    cell
    emit(0x8faf0014);  // lw    $t7, 20($sp)    passes
    emit(0x3c0a1f80);  // lui   $t2, 0x1f80
    loop = s_out;
    for (i = 0; i < 64; i++) {
        if (s_kind[i] == NONE) continue;
        emit(0x8c880000 | i * 4);  // lw    $t0, i * 4($a0)
        emit(0);
        emit((i < 32 ? 0x48880000 : 0x48c80000) | rd(i));  // mtc2/ctc2 $t0, i
    }
    nops(12);
    while (((uint32_t)s_out + 5 * 4 + busy * 4 - align * 4) & 15) emit(0);
    emit(0x8d4b1120);  // lw    $t3, 0x1120($t2)
    emit(0);
    emit(0x01605821);  // move  $t3, $t3        waits for the load
    emit(0);
    emit(0);
    if (early) {
        s_write[page] = s_out++;
        nops(gap);
    }
    if (busy) emit(0x4a000000 | COP2_NCLIP);
    emit(0x4a000000 | command);
    nops(n);
    if (early) {
        emit(0);
    } else {
        s_write[page] = s_out++;
    }
    // A load right here would hold the write in the pipeline and make it last.
    nops(4);
    emit(0x8d4c1120);  // lw    $t4, 0x1120($t2)
    emit(0);
    emit(0x01806021);  // move  $t4, $t4
    nops(NMAX + 8);
    for (i = 0; i < 64; i++) {
        emit((i < 32 ? 0x48020000 : 0x48420000) | rd(i));  // mfc2/cfc2 $v0, i
        emit(0);
        emit(0xacc20000 | i * 4);  // sw    $v0, i * 4($a2)
    }
    emit(0x018b6023);                                  // subu  $t4, $t4, $t3
    emit(0x25efffff);                                  // addiu $t7, $t7, -1
    emit(0x15e00000 | ((loop - s_out - 1) & 0xffff));  // bnez $t7, loop
    emit(0xacec0000);                                  // sw    $t4, 0($a3)
    emit(0x03e00008);                                  // jr    $ra
    emit(0);
}

static void makePages(const struct Command* c, int align, int busy) {
    int n;
    for (n = 0; n <= NMAX; n++) makePage(n, c->code, n, align, busy, -1);
    makePage(LATE, c->code, NLATE, align, busy, -1);
    makePage(EARLY, c->code, NLATE, align, busy, 4);
}

struct Result {
    uint32_t regs[64];
    uint32_t cycles;
};

static void run(int page, uint32_t value, const uint32_t* cell, int cached, struct Result* r) {
    if (!cached) syscall_flushCache();
    ((Routine)s_code[page])(s_in, value, r->regs, &r->cycles, cell, cached ? 2 : 1);
    r->cycles &= 0xffff;
}

// SXYP, IRGB and ORGB show other registers, LZCS and LZCR belong to no command.
static int same(const struct Result* a, const struct Result* b, int except) {
    int i;
    for (i = 0; i < 64; i++) {
        if (i == 15 || (i >= 28 && i <= 31) || i == except) continue;
        if (a->regs[i] != b->regs[i]) return 0;
    }
    return 1;
}

static void fail(const struct Command* c, int reg, const char* what, int is, int expected) {
    s_bad++;
    ramsyscall_printf("BAD %s %s: %s is %d, expected %d\n", c->name, s_names[reg], what, is, expected);
}

// The cycles from one read of the counter to the other without the N.
#define FIXED_CYCLES 15

// Returns N, and in vertices[] the N of the three FIFO entries alone.
static int measure(const struct Command* c, const struct Cell* cell, int half, uint32_t write, const uint32_t* from,
                   int busy, int cached, int check, int* vertices) {
    static struct Result plain, late, early, r;
    uint32_t value = changed(cell->reg, half);
    int fifo = c->fifo;
    int last = 0;
    int good = 0;
    int early_good = 0;
    int slow = 0;
    int n, i;
    int max = c->cycles + 4 < NMAX ? c->cycles + 4 : NMAX;
    if (from) *(volatile uint32_t*)from = value;
    for (n = 0; n < NMAX + 3; n++) *s_write[n] = write;
    if (check) {
        *s_write[LATE] = 0;
        syscall_flushCache();
        run(LATE, value, from, 1, &plain);
        *s_write[LATE] = write;
    }
    syscall_flushCache();
    run(LATE, value, from, 1, &late);
    run(EARLY, value, from, 1, &early);
    if (vertices) vertices[0] = vertices[1] = vertices[2] = 0;
    if (check) {
        if (late.cycles != FIXED_CYCLES + NLATE) fail(c, cell->reg, "cycles", late.cycles, FIXED_CYCLES + NLATE);
        if (late.regs[cell->reg] != value) fail(c, cell->reg, "late value", late.regs[cell->reg], value);
        if (late.regs[FLAG]) fail(c, cell->reg, "FLAG, late write", late.regs[FLAG], 0);
        if (early.regs[FLAG]) fail(c, cell->reg, "FLAG, early write", early.regs[FLAG], 0);
        if (cell->use == INTERNAL) {
            // Not an input: before the command, the write has no effect.
            if (!same(&plain, &early, -1)) fail(c, cell->reg, "early write has effect", 1, 0);
        } else if (cell->use == 0) {
            if (same(&plain, &early, cell->reg)) fail(c, cell->reg, "early write has effect", 0, 1);
        } else {
            for (i = 0; i < 3; i++) {
                int differs = plain.regs[fifo + i] != early.regs[fifo + i];
                if (differs != ((cell->use >> i) & 1)) fail(c, cell->reg, "vertex result changes", differs, !differs);
            }
        }
    }
    for (n = 0; n <= max; n++) {
        run(n, value, from, cached, &r);
        if (r.cycles != late.cycles - NLATE + n) slow++;
        if (same(&r, &late, -1)) {
            good++;
        } else {
            last = n + 1;
            early_good += good;
            good = 0;
        }
        for (i = 0; i < 3 && vertices; i++) {
            if (r.regs[fifo + i] != late.regs[fifo + i]) vertices[i] = n + 1;
        }
    }
    // An input is read once and for all: no good run with fewer instructions than
    // a bad one.
    if (check && cell->use != INTERNAL && early_good) fail(c, cell->reg, "good runs below N", early_good, 0);
    // LWC2 takes a memory access more, which can end after the counter is read.
    if (cached && !from && slow) fail(c, cell->reg, "runs with a stall", slow, 0);
    return last;
}

static int s_cells;
// N by scene for each half.
static int s_found[MAXCELLS][2][SCENES];

// DPCT and NCLIP read three FIFO entries, one after another. The FIFOs are rings,
// and which entry is RGB0 or SXY0 depends on how many values were stored before.
// The N belong to the entries. The first three cells are the three registers.
static void testRing(const struct Command* c) {
    int scene, half, i;
    int seen = 0;
    for (scene = 0; scene < SCENES; scene++) {
        for (half = 0; half < 2; half++) {
            const int* expected = c->ring[half];
            int first = 0;
            if (expected[0] == NA) continue;
            while (first < 3 && s_found[first][half][scene] != expected[0]) first++;
            seen |= 1 << (half * 4 + first);
            for (i = 0; i < 3; i++) {
                int n = s_found[(first + i) % 3][half][scene];
                if (n != expected[i]) fail(c, c->cells[i].reg, "N of the entry", n, expected[i]);
            }
        }
    }
    // Each of the three was the first entry in one of the scenes.
    if ((seen & 15) != 7) fail(c, c->cells[0].reg, "positions seen", seen & 15, 7);
}

// The other way round: the smallest number of instructions from a write to the
// command for the command to use the new value. The pages 0 to 4 are used.
static void testLead(const struct Command* c, int lead[][SCENES], int scene) {
    const struct Cell* cell;
    int i, gap;
    for (gap = 0; gap <= 4; gap++) makePage(gap, c->code, NLATE, 0, 0, gap);
    for (cell = c->cells, i = 0; cell->reg != END; cell++, i++) {
        static struct Result early, r;
        uint32_t value = changed(cell->reg, 2);
        for (gap = 0; gap <= 4; gap++) *s_write[gap] = move(cell->reg);
        syscall_flushCache();
        run(4, value, 0, 1, &early);
        lead[i][scene] = 0;
        for (gap = 0; gap < 4; gap++) {
            run(gap, value, 0, 1, &r);
            if (!same(&early, &r, -1)) lead[i][scene] = gap + 1;
        }
        // In a ring, the need belongs to the entry, too.
        if (c->ring && i < 3) {
            int first = 0;
            while (first < 3 && s_found[first][0][scene] != c->ring[0][0]) first++;
            int expected = c->ring[2][(i + 3 - first) % 3];
            if (lead[i][scene] != expected) fail(c, cell->reg, "write to use", lead[i][scene], expected);
        }
    }
}

static void testCommand(const struct Command* c) {
    static int lead[MAXCELLS][SCENES];
    static int whole[MAXCELLS];
    const struct Cell* cell;
    int scene, half, i;
    for (scene = 0; scene < SCENES; scene++) {
        // Two more entries for the SXY, SZ and color FIFOs, one for each pass.
        static struct Result r;
        setScene(scene);
        makePage(0, COP2_RTPS(1, 0), 0, 0, 0, -1);
        makePage(1, COP2_NCS(1, 1), 0, 0, 0, -1);
        *s_write[0] = *s_write[1] = 0;
        syscall_flushCache();
        run(0, 0, 0, 1, &r);
        run(1, 0, 0, 1, &r);
        makePages(c, 0, 0);
        for (cell = c->cells, i = 0; cell->reg != END; cell++, i++) {
            for (half = 0; half < 2; half++) {
                int vertices[3];
                if (cell->n[half] == NA) continue;
                s_found[i][half][scene] = measure(c, cell, half, move(cell->reg), 0, 0, 1, 1, vertices);
                if (scene == 0 && c->fifo && cell->use == 7) {
                    ramsyscall_printf("VERTEX %s %s.%d = %d,%d,%d\n", c->name, s_names[cell->reg], half, vertices[0],
                                      vertices[1], vertices[2]);
                }
            }
        }
        testLead(c, lead, scene);
    }
    setScene(0);
    for (cell = c->cells, i = 0; cell->reg != END; cell++, i++) {
        int worst = 0;
        int moves = 0;
        int max[2] = {NA, NA};
        ramsyscall_printf("LATCH %s %s", c->name, s_names[cell->reg]);
        for (half = 0; half < 2; half++) {
            const int* f = s_found[i][half];
            int n = f[0];
            if (cell->n[half] == NA) {
                ramsyscall_printf(" -");
                continue;
            }
            for (scene = 1; scene < SCENES; scene++) {
                if (f[scene] > n) n = f[scene];
            }
            ramsyscall_printf(" %d", n);
            if (f[0] != f[1] || f[0] != f[2]) ramsyscall_printf("(%d,%d,%d)", f[0], f[1], f[2]);
            if (n > worst) worst = n;
            s_cells++;
            if (f[0] != f[1] || f[0] != f[2]) {
                if (!c->ring) moves = 1;
            }
            max[half] = n;
        }
        int use = lead[i][0];
        for (scene = 1; scene < SCENES; scene++) {
            if (lead[i][scene] > use) use = lead[i][scene];
        }
        ramsyscall_printf(" lead %d", use);
        if (c->ring && i < 3) ramsyscall_printf("(%d,%d,%d)", lead[i][0], lead[i][1], lead[i][2]);
        ramsyscall_printf("\n");
        if (use != cell->lead) fail(c, cell->reg, "write to use", use, cell->lead);
        for (half = 0; half < 2; half++) {
            if (max[half] != cell->n[half]) fail(c, cell->reg, half ? "N, upper" : "N", max[half], cell->n[half]);
        }
        if (moves) fail(c, cell->reg, "N differs by scene", 1, 0);
        whole[i] = worst;
    }
    if (c->ring) testRing(c);
    // The same with the cache flushed before each run: line fills hold the write
    // back, and fewer instructions are enough. At word 0 to 3 of a cache line.
    static int flushed[MAXCELLS][AMAX];
    int align;
    for (align = 0; align < AMAX; align++) {
        makePages(c, align, 0);
        for (cell = c->cells, i = 0; cell->reg != END; cell++, i++) {
            flushed[i][align] = measure(c, cell, 2, move(cell->reg), 0, 0, 0, 0, 0);
            if (flushed[i][align] > whole[i]) fail(c, cell->reg, "N, flushed", flushed[i][align], whole[i]);
        }
    }
    // Right behind an NCLIP that is still running, and with LWC2.
    makePages(c, 0, 0);
    for (cell = c->cells, i = 0; cell->reg != END; cell++, i++) {
        int f = whole[i];
        ramsyscall_printf("ALSO %s %s %d flushed %d,%d,%d,%d", c->name, s_names[cell->reg], f, flushed[i][0],
                          flushed[i][1], flushed[i][2], flushed[i][3]);
        if (cell->reg < 32) {
            int ram = measure(c, cell, 2, load(cell->reg), &s_ram, 0, 1, 0, 0);
            int scratch = measure(c, cell, 2, load(cell->reg), (uint32_t*)0x1f800040, 0, 1, 0, 0);
            int m = measure(c, cell, 2, move(cell->reg), 0, 0, 1, 0, 0);
            ramsyscall_printf(" lwc2 RAM %d scratchpad %d mtc2 %d\n", ram, scratch, m);
            if (scratch != m) fail(c, cell->reg, "N, LWC2 scratchpad", scratch, m);
            if (ram > m) fail(c, cell->reg, "N, LWC2 RAM", ram, m);
        } else {
            ramsyscall_printf("\n");
        }
    }
    makePages(c, 0, 1);
    for (cell = c->cells, i = 0; cell->reg != END; cell++, i++) {
        int n = measure(c, cell, 2, move(cell->reg), 0, 1, 1, 0, 0);
        // The position of the FIFOs is not the one of whole[].
        if (c->ring && i < 3) continue;
        if (n != whole[i]) fail(c, cell->reg, "N behind an NCLIP", n, whole[i]);
    }
}

int main(void) {
    unsigned i;
    uint32_t sr;
    __asm__ volatile("mfc0 %0, $12" : "=r"(sr));
    __asm__ volatile("mtc0 %0, $12; nop; nop" : : "r"((sr | 0x40000000) & ~1));
    *(volatile uint16_t*)0x1f801124 = 0;  // root counter 2: system clock, free running
    ramsyscall_printf("LATCH-START\n");
    for (i = 0; i < sizeof(s_commands) / sizeof(s_commands[0]); i++) testCommand(&s_commands[i]);
    __asm__ volatile("mtc0 %0, $12; nop; nop" : : "r"(sr));
    ramsyscall_printf("LATCH-DONE cells=%d\n", s_cells);
    ramsyscall_printf("LATCH-%s bad=%d\n", s_bad ? "FAIL" : "PASS", s_bad);
    return s_bad != 0;
}
