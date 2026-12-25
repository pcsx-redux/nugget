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

// Which words of the I/O and control areas answer a load and which raise a bus
// error, where each device window ends, and what the unused words read as.
// Every access is one lw from uncached code with interrupts masked and the
// exception caught (bus_op, shared with bus-boundary).
//
// The emulator raises a bus error past the scratchpad, on its interpreter. The
// other cases need every unused word and window end right, and it has some of
// them wrong.

#include <stdint.h>

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(

struct BusOp {
    uint32_t addr, value, kind, ramsize, v, cause, epc, badv, count, pc, rsDuring, rsBefore;
};
void bus_op(struct BusOp *op);
void bus_handler(void);

#define P ramsyscall_printf
#define REG(a) (*(volatile uint32_t *)(a))
#define K1(a) (((uint32_t)(a) & 0x1fffffffu) | 0xa0000000u)

static uint32_t s_vec[4];
static uint32_t s_dev[9];
static int s_crit;
static struct BusOp s_op;

// One lw. Returns 1 when it raised a data bus error, 2 for any other exception.
static int load(uint32_t addr) {
    s_op.addr = addr;
    s_op.value = 0x5a000000u | (addr & 0xffffffu) >> 2;
    s_op.kind = 1;
    s_op.ramsize = 0xffffffffu;
    s_op.count = 0;
    bus_op(&s_op);
    if (!s_op.count) return 0;
    return ((s_op.cause >> 2) & 31) == 7 ? 1 : 2;
}

struct Range {
    uint32_t start;
    uint32_t end;
};

static int inside(const struct Range *r, int n, uint32_t a) {
    for (int i = 0; i < n; i++)
        if (a >= r[i].start && a < r[i].end) return 1;
    return 0;
}

static int s_bad;
static int s_faults;
static int s_oks;
// Loads every word of a range, prints the runs that fault, and counts the words
// that differ from the expected gaps. Words in `skip` are not touched.
static void scan(uint32_t start, uint32_t end, const struct Range *gaps, int ngaps, const struct Range *skip, int nskip) {
    uint32_t runStart = start;
    int last = -1;
    s_bad = 0;
    s_faults = 0;
    s_oks = 0;
    P("SCAN %08x-%08x:", start, end - 1);
    for (uint32_t a = start; a < end; a += 4) {
        if (inside(skip, nskip, a)) {
            if (last > 0) P(" fault%d %08x-%08x", last, runStart, a - 1);
            last = -1;
            continue;
        }
        int f = load(a);
        if (f) s_faults++;
        else s_oks++;
        if (f != last) {
            if (last > 0) P(" fault%d %08x-%08x", last, runStart, a - 1);
            runStart = a;
            last = f;
        }
        if (f != inside(gaps, ngaps, a)) {
            if (s_bad++ < 8) P(" [unexpected %d at %08x]", f, a);
        }
    }
    if (last > 0) P(" fault%d %08x-%08x", last, runStart, end - 1);
    P(" (%d fault, %d answer)\n", s_faults, s_oks);
}

static void window(int reg, uint32_t size) {
    volatile uint32_t *r = (volatile uint32_t *)0xbf801000u + reg;
    *r = (*r & ~0x001f0000u) | (size << 16);
    (void)*r;
}

)

CESTER_BEFORE_ALL(io_map,
    volatile uint32_t *vec = (volatile uint32_t *)0xa0000080u;
    uint32_t h = K1(bus_handler);
    s_crit = enterCriticalSection();
    for (int i = 0; i < 4; i++) s_vec[i] = vec[i];
    for (int i = 0; i < 9; i++) s_dev[i] = REG(0xbf801000u + i * 4);
    vec[0] = 0x3c1a0000u | ((h + 0x8000u) >> 16); /* lui k0, %hi */
    vec[1] = 0x275a0000u | (h & 0xffffu);         /* addiu k0, k0, %lo */
    vec[2] = 0x03400008u;                         /* jr k0 */
    vec[3] = 0;
    P("DEV0 %08x DEV1 %08x DEV2 %08x DEV8 %08x\n", s_dev[2], s_dev[3], s_dev[4], s_dev[7]);
)

CESTER_AFTER_ALL(io_map,
    volatile uint32_t *vec = (volatile uint32_t *)0xa0000080u;
    for (int i = 0; i < 9; i++) REG(0xbf801000u + i * 4) = s_dev[i];
    for (int i = 0; i < 4; i++) vec[i] = s_vec[i];
    syscall_flushCache();
    if (s_crit) leaveCriticalSection();
)

// 1F801000h-1F801FFFh. The data ports of the SIOs, the CD-ROM and the GPU are
// left alone, since a load there has side effects.
CESTER_MAYBE_TEST(io_area, io_map,
    static const struct Range gaps[] = {{0x1f801024u, 0x1f801040u}, {0x1f801064u, 0x1f801070u},
        {0x1f801078u, 0x1f801080u}, {0x1f801140u, 0x1f801800u}, {0x1f801804u, 0x1f801810u},
        {0x1f801818u, 0x1f801820u}, {0x1f801828u, 0x1f801c00u}};
    static const struct Range skip[] = {{0x1f801040u, 0x1f801044u}, {0x1f801050u, 0x1f801054u},
        {0x1f801800u, 0x1f801804u}, {0x1f801810u, 0x1f801814u}};
    scan(0x1f801000u, 0x1f802000u, gaps, 7, skip, 4);
    cester_assert_int_eq(0, s_bad);
    cester_assert_int_ne(0, s_faults);
    cester_assert_int_ne(0, s_oks);
)

// FFFE0000h-FFFE03FFh, and samples of the rest of KSEG2.
CESTER_MAYBE_TEST(control_area, io_map,
    static const struct Range gaps[] = {{0xfffe0020u, 0xfffe0100u}, {0xfffe0140u, 0xfffe0400u}};
    scan(0xfffe0000u, 0xfffe0400u, gaps, 2, gaps, 0);
    cester_assert_int_eq(0, s_bad);
    static const uint32_t far[] = {0xc0000000u, 0xc0001000u, 0xe0000000u, 0xff000000u, 0xfffdfffcu, 0xfffe1000u, 0xfffffffcu};
    for (int i = 0; i < 7; i++) {
        int f = load(far[i]);
        P("KSEG2 %08x fault%d v=%08x\n", far[i], f, s_op.v);
        cester_assert_int_eq(1, f);
    }
)

// KUSEG above the first 512 Mbytes.
CESTER_MAYBE_TEST(high_kuseg, io_map,
    static const uint32_t a[] = {0x20000000u, 0x3ffffffcu, 0x40000000u, 0x5f801070u, 0x60000000u, 0x7ffffffcu};
    for (int i = 0; i < 6; i++) {
        int f = load(a[i]);
        P("KUSEG %08x fault%d v=%08x\n", a[i], f, s_op.v);
        cester_assert_int_eq(1, f);
    }
)

// The unused words of the control area return what was last on the internal
// data bus: here the pattern that bus_op stores right before the load, another
// one for each address. The ones after timer 2 read 0.
CESTER_MAYBE_TEST(unused_words, io_map,
    static const struct Range r[] = {{0xfffe0000u, 0xfffe0020u}, {0xfffe0100u, 0xfffe0130u}, {0xfffe0134u, 0xfffe0140u}};
    for (int i = 0; i < 3; i++)
        for (uint32_t a = r[i].start; a < r[i].end; a += 4) {
            int f = load(a);
            if (s_op.v != s_op.value) P("UNUSED %08x %08x, last stored %08x\n", a, s_op.v, s_op.value);
            cester_assert_int_eq(0, f);
            cester_assert_uint_eq(s_op.value, s_op.v);
        }
    for (uint32_t a = 0x1f801130u; a < 0x1f801140u; a += 4) {
        int f = load(a);
        cester_assert_int_eq(0, f);
        cester_assert_uint_eq(0, s_op.v);
    }
)

// The default DEV1 window is one byte: the first word answers, the next does not.
CESTER_MAYBE_TEST(dev1_default_end, io_map,
    cester_assert_uint_eq(0, (s_dev[3] >> 16) & 0x1f);
    cester_assert_int_eq(0, load(0x1fa00000u));
    for (uint32_t o = 4; o < 0x200000; o <<= 1) {
        int f = load(0x1fa00000u + o);
        if (f != 1) P("DEV1 +%x fault%d\n", o, f);
        cester_assert_int_eq(1, f);
    }
)

// The largest size of each window. The last word faults at the size found at
// startup and answers at the large one.
CESTER_MAYBE_TEST(window_sizes, io_map,
    static const struct { int reg; uint32_t size; uint32_t base; uint32_t len; } w[] = {
        {2, 0x17, 0x1f000000u, 0x800000u}, {3, 0x15, 0x1fa00000u, 0x200000u},
        {4, 0x16, 0x1fc00000u, 0x400000u}, {7, 0x0d, 0x1f802000u, 0x2000u}
    };
    for (int i = 0; i < 4; i++) {
        uint32_t lastWord = w[i].base + w[i].len - 4;
        P("WINDOW reg%d size %02x\n", w[i].reg, w[i].size);
        int before = load(lastWord);
        window(w[i].reg, w[i].size);
        int during = load(lastWord);
        uint32_t v = s_op.v;
        REG(0xbf801000u + w[i].reg * 4) = s_dev[w[i].reg];
        int after = load(lastWord);
        P("WINDOW reg%d size %02x: %08x fault%d, fault%d v=%08x, fault%d\n", w[i].reg, w[i].size, lastWord, before, during, v, after);
        cester_assert_int_eq(1, before);
        cester_assert_int_eq(0, during);
        cester_assert_int_eq(1, after);
    }
)

// With a 4 Mbyte window the 512 Kbyte ROM repeats eight times.
CESTER_MAYBE_TEST(rom_mirrors, io_map,
    uint32_t want = REG(0xbfc00000u);
    uint32_t want2 = REG(0xbfc12340u);
    window(4, 0x16);
    for (uint32_t o = 0; o < 0x400000u; o += 0x80000u) {
        int f = load(0x1fc00000u + o);
        uint32_t v = s_op.v;
        load(0x1fc12340u + o);
        P("ROM +%06x fault%d %08x %08x\n", o, f, v, s_op.v);
        cester_assert_int_eq(0, f);
        cester_assert_uint_eq(want, v);
        cester_assert_uint_eq(want2, s_op.v);
    }
    REG(0xbf801010u) = s_dev[4];
    cester_assert_uint_ne(want, want2);
)

// The scratchpad is not reachable through KSEG1, and ends after 400h bytes.
CESTER_TEST(scratchpad, io_map,
    static const struct Range all[] = {{0xbf800000u, 0xbf801000u}};
    static const struct Range tail[] = {{0x1f800400u, 0x1f801000u}};
    scan(0xbf800000u, 0xbf801000u, all, 1, all, 0);
    cester_assert_int_eq(0, s_bad);
    scan(0x1f800000u, 0x1f801000u, tail, 1, tail, 0);
    cester_assert_int_eq(0, s_bad);
)
