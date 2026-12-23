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

// The latency tests with the code in the i-cache.
//
//   cop2 CMD; nop x N; mtc2/ctc2 canary, reg
//
// The smallest N at which the command no longer sees the canary, for the cells
// of tests/gte/latency*. Those tests are straight code much larger than the
// i-cache, so line fills fall between the command and the write. They hold the
// write back while the command goes on, and N comes out too small. Here every
// sequence is a small routine that runs twice, with only the second run
// counted, at a place in the cache that nothing else uses in between.
//
// It runs at A = 0..3, the word of the 16 byte cache line the routine starts
// at, and at two places in the cache. If all eight agree, the cache had no part
// in it. Six runs each, because now and then one comes out a step early. One
// more pass with the cache flushed before each run shows what the line fills do.

#define GWU_CELLS_ONLY
#include "gwu.h"

#define MOVES_WITH_FIFO -1
#include "expected.h"

// The longest command takes 44 cycles.
#define NMAX 44
#define NMAX_FLUSHED 24
#define AMAX 4
#define PLACES 2

#define CACHE_SIZE 4096
#define CACHE_WORDS (CACHE_SIZE / 4)
// Room for the longest routine, and more than a scene and run() take. One scene
// calls the one right before it.
#define ROUTINE_SIZE 0x100
#define BEFORE_SCENE 0x200
#define SCENE_SIZE 0x600
#define RUN_SIZE 0x280
#define REPEATS 6

#define FAMILIES(X) X(lighting) X(singles) X(perspective) X(math) X(dpc) X(color) X(mvmva) X(misc)
#define DECL(f)                           \
    extern const GwuCell gwu_cells_##f[]; \
    extern const int gwu_count_##f;
FAMILIES(DECL)
#define FAM(f) {gwu_cells_##f, &gwu_count_##f},
static const struct {
    const GwuCell* cells;
    const int* count;
} s_families[] = {FAMILIES(FAM)};

typedef void (*Routine)(uint32_t canary);

// One cache sized page for each N, so that all have the same place in the cache.
static uint32_t s_code[NMAX + 1][CACHE_WORDS] __attribute__((aligned(CACHE_SIZE)));
static uint32_t s_references[2][CACHE_WORDS / 4];

static uint32_t command(const GwuCell* c) { return 0x4a000000 | (c->op & 0x01ffffff); }
static uint32_t write(const GwuCell* c) { return (c->ctrl ? 0x48c40000 : 0x48840000) | (c->reg << 11); }

static Routine routine(uint32_t* out, uint32_t first, int nops, uint32_t second) {
    Routine ret = (Routine)out;
    int i;
    // The canary is an argument, which the caller may have loaded from RAM just
    // before the call. A write that has to wait for it comes late.
    for (i = 0; i < 8; i++) *out++ = 0;
    *out++ = first;
    while (nops--) *out++ = 0;
    *out++ = second;
    *out++ = 0x03e00008;  // jr $ra
    *out++ = 0;
    return ret;
}

static __attribute__((noinline)) void run(const GwuCell* c, Routine f, int cached, probe_result_t* r) {
    if (cached) {
        c->scene();
        f(c->canary);
        c->scene();
    } else {
        c->scene();
        syscall_flushCache();
    }
    f(c->canary);
    read_full_state(r);
}

static int overlap(uint32_t a, uint32_t aSize, uint32_t b, uint32_t bSize) {
    return ((b - a) & (CACHE_SIZE - 1)) < aSize || ((a - b) & (CACHE_SIZE - 1)) < bSize;
}

// The n-th free place in the cache.
static uint32_t findPlace(const GwuCell* c, int n) {
    uint32_t place;
    for (place = 0; place < CACHE_SIZE - ROUTINE_SIZE; place += ROUTINE_SIZE) {
        if (overlap(place, ROUTINE_SIZE, (uint32_t)c->scene - BEFORE_SCENE, SCENE_SIZE)) continue;
        if (overlap(place, ROUTINE_SIZE, (uint32_t)run, RUN_SIZE)) continue;
        if (n-- == 0) return place;
    }
    return 0xffffffff;
}

// Runs that were late although others with the same N, or a longer one, were not.
static int s_odd;

// The smallest N from which on every result is the late one.
static int latch(const GwuCell* c, const Routine* f, int max, int repeats, const probe_result_t* late, int cached) {
    int n;
    int last = 0;
    int lates = 0;
    for (n = 0; n <= max; n++) {
        int i;
        int count = 0;
        for (i = 0; i < repeats; i++) {
            probe_result_t r;
            run(c, f[n], cached, &r);
            count += results_equal(&r, late);
        }
        if (count != repeats) {
            last = n + 1;
            s_odd += lates + count;
            lates = 0;
        } else {
            lates += count;
        }
    }
    return last;
}

struct Measurement {
    int n;
    int same;
    int blind;
    int odd;
    int flushed[AMAX];
};

static struct Measurement measure(const GwuCell* c) {
    Routine lateWrite = routine(s_references[0], command(c), 64, write(c));
    Routine earlyWrite = routine(s_references[1], write(c), 4, command(c));
    probe_result_t late;
    probe_result_t early;
    struct Measurement m = {0, 1, 0, 0, {0}};
    int p;
    int a;
    int n;
    syscall_flushCache();
    run(c, lateWrite, 1, &late);
    run(c, earlyWrite, 1, &early);
    m.blind = results_equal(&late, &early);
    s_odd = 0;
    for (p = 0; p < PLACES; p++) {
        uint32_t place = findPlace(c, p * 2);
        for (a = 0; a < AMAX; a++) {
            Routine f[NMAX + 1];
            for (n = 0; n <= NMAX; n++) f[n] = routine(&s_code[n][place / 4 + a], command(c), n, write(c));
            syscall_flushCache();
            n = latch(c, f, NMAX, REPEATS, &late, 1);
            if (p + a > 0 && n != m.n) m.same = 0;
            if (n > m.n) m.n = n;
            if (p > 0) continue;
            m.odd = s_odd;
            m.flushed[a] = latch(c, f, NMAX_FLUSHED, 1, &late, 0);
            s_odd = m.odd;
        }
    }
    m.odd = s_odd;
    return m;
}

static int print(const GwuCell* c, const struct Measurement* m, int expected) {
    // An early canary has to change something, or N means nothing.
    int good = m->same && !m->blind && (expected < 0 || m->n == expected);
    ramsyscall_printf("LATCH %s = %d flushed %d,%d,%d,%d odd %d%s%s", c->label, m->n, m->flushed[0], m->flushed[1],
                      m->flushed[2], m->flushed[3], m->odd, m->same ? "" : " MOVES", m->blind ? " BLIND" : "");
    if (expected >= 0 && m->n != expected) ramsyscall_printf(" EXPECTED %d", expected);
    ramsyscall_printf("\n");
    return good;
}

static int sameLabel(const char* a, const char* b) {
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}

// The other way round: the smallest number of instructions from a write to the
// command for the command to use the new value.
static int writeToUse(const GwuCell* c) {
    uint32_t place = findPlace(c, 0) / 4;
    Routine early = routine(&s_code[3][place], write(c), 4, command(c));
    probe_result_t expected;
    int last = 0;
    int n;
    for (n = 0; n < 3; n++) routine(&s_code[n][place], write(c), n, command(c));
    syscall_flushCache();
    run(c, early, 1, &expected);
    for (n = 0; n < 3; n++) {
        int i;
        for (i = 0; i < REPEATS; i++) {
            probe_result_t r;
            run(c, (Routine)&s_code[n][place], 1, &r);
            if (!results_equal(&r, &expected)) last = n + 1;
        }
    }
    return last;
}

// DPCT and the color FIFO. The FIFO is a ring, and which of its entries is RGB0
// depends on how many colors have been pushed before. The N of RGB0, RGB1 and
// RGB2 belong to the entries: one more color moves them on by one register.
static int fifo(const GwuCell* rgb0) {
    static const int expected[3] = {5, 9, 14};
    int found[3][3];
    int use[3][3];
    int bad = 0;
    int pushed;
    int i;
    for (pushed = 0; pushed < 3; pushed++) {
        for (i = 0; i < 3; i++) {
            struct Measurement m = measure(&rgb0[i]);
            ramsyscall_printf("pushed +%d ", pushed);
            if (!print(&rgb0[i], &m, -1)) bad++;
            found[pushed][i] = m.n;
            use[pushed][i] = writeToUse(&rgb0[i]);
            ramsyscall_printf("pushed +%d %s write to use %d\n", pushed, rgb0[i].label, use[pushed][i]);
        }
        cop2_cmd(COP2_DPCS(1, 1));
        cop2_cmd(COP2_NCLIP);
    }
    for (pushed = 0; pushed < 3; pushed++) {
        int first = 0;
        while (first < 3 && found[pushed][first] != expected[0]) first++;
        for (i = 0; i < 3; i++) {
            if (first == 3 || found[pushed][(first + i) % 3] != expected[i]) bad++;
            if (found[pushed][i] != found[0][(i + pushed) % 3]) bad++;
            // Only the entry that is read first needs the write early.
            if (use[pushed][i] != (i == first ? 2 : 0)) bad++;
        }
    }
    return bad;
}

int main(void) {
    unsigned family;
    unsigned cells = 0;
    int bad = 0;
    int odd = 0;
    uint32_t sr;
    gte_enable();
    sr = irq_disable();
    ramsyscall_printf("LATCH-START\n");
    for (family = 0; family < sizeof(s_families) / sizeof(s_families[0]); family++) {
        int i;
        for (i = 0; i < *s_families[family].count; i++) {
            const GwuCell* c = &s_families[family].cells[i];
            struct Measurement m;
            if (cells >= sizeof(s_expected) / sizeof(s_expected[0]) || !sameLabel(c->label, s_expected[cells].label)) {
                ramsyscall_printf("no expected value for %s\n", c->label);
                return 1;
            }
            if (s_expected[cells].n == MOVES_WITH_FIFO) {
                if (c->reg == 20) bad += fifo(c);
            } else {
                m = measure(c);
                if (!print(c, &m, s_expected[cells].n)) bad++;
                odd += m.odd;
            }
            cells++;
        }
    }
    irq_restore(sr);
    ramsyscall_printf("LATCH-DONE cells=%d odd=%d\n", cells, odd);
    ramsyscall_printf("LATCH-%s bad=%d\n", bad ? "FAIL" : "PASS", bad);
    return bad != 0;
}
