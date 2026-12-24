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

/* What sb, sh, sw, swl and swr leave in 32-bit registers inside the CPU and in
 * 16-bit SPU registers. The CPU puts the shifted source word on the bus. The
 * registers inside the CPU take all of it, whatever the width of the store. The
 * SPU takes the halfword that is addressed, and ignores a store to an odd byte.
 *
 * The 16-bit registers of the two serial ports each take their own half of the
 * shifted word, and the cache control register takes only stores to its first
 * byte.
 */

CESTER_BODY(
    void rw_sb(uint32_t addr, uint32_t off, uint32_t value);
    void rw_sh(uint32_t addr, uint32_t off, uint32_t value);
    void rw_sw(uint32_t addr, uint32_t off, uint32_t value);
    void rw_swl(uint32_t addr, uint32_t off, uint32_t value);
    void rw_swr(uint32_t addr, uint32_t off, uint32_t value);
    void installExceptionHandlers(uint32_t (*handler)(uint32_t * regs, uint32_t from));
    void uninstallExceptionHandlers();

#define R32(a) (*(volatile uint32_t *)(a))
#define R16(a) (*(volatile uint16_t *)(a))
#define A_DPCR 0xbf8010f0
#define A_IMASK 0xbf801074
#define A_F8 0xbf8010f8
#define A_FC 0xbf8010fc
#define A_SPUCNT 0xbf801daa
#define A_MEMCTRL 0xbf801000
#define A_RAM_SIZE 0xbf801060
#define A_MDEC0 0xbf801820
#define A_MDEC1 0xbf801824
#define A_BCC 0xfffe0130

    typedef void (*StoreFn)(uint32_t addr, uint32_t off, uint32_t value);
    struct Store {
        const char *name;
        StoreFn fn;
        uint32_t off;
        int shift; // of the source word on the bus, left when positive
        int half;  // SPU: 0 or 1 = the halfword written, 2 = both, -1 = none
    };
    static const struct Store s_stores[15] = {
        {"sw", rw_sw, 0, 0, 2},     {"sh", rw_sh, 0, 0, 0},     {"sh", rw_sh, 2, 16, 1},
        {"sb", rw_sb, 0, 0, 0},     {"sb", rw_sb, 1, 8, -1},    {"sb", rw_sb, 2, 16, 1},    {"sb", rw_sb, 3, 24, -1},
        {"swl", rw_swl, 0, -24, 0}, {"swl", rw_swl, 1, -16, 0}, {"swl", rw_swl, 2, -8, 0},  {"swl", rw_swl, 3, 0, 2},
        {"swr", rw_swr, 0, 0, 2},   {"swr", rw_swr, 1, 8, 0},   {"swr", rw_swr, 2, 16, 1},  {"swr", rw_swr, 3, 24, -1},
    };
    static const uint32_t s_bases[3] = {0x00000000, 0xffffffff, 0x11223344};
    static const uint32_t s_sources[2] = {0xaabbccdd, 0xfedcba98};

    static uint32_t onBus(uint32_t v, int shift) { return shift < 0 ? v >> -shift : v << shift; }

    // Tries every store on a register inside the CPU, returns how many gave the
    // full bus word.
    static unsigned fullWords(uint32_t reg, uint32_t mask) {
        unsigned good = 0;
        for (unsigned b = 0; b < 3; b++) for (unsigned s = 0; s < 2; s++) for (unsigned i = 0; i < 15; i++) {
            const struct Store * st = &s_stores[i];
            R32(reg) = s_bases[b];
            st->fn(reg, st->off, s_sources[s]);
            uint32_t got = R32(reg) & mask;
            uint32_t want = onBus(s_sources[s], st->shift) & mask;
            if (got == want) { good++; continue; }
            ramsyscall_printf("%08x %s+%d of %08x over %08x: %08x, expected %08x\n", reg, st->name, st->off, s_sources[s], s_bases[b], got, want);
        }
        return good;
    }

    // Same for a pair of SPU registers. The SPU can miss the lower half of a
    // 4-byte store, so there only the upper half is judged.
    static unsigned s_missedLow;
    static unsigned spuHalves(uint32_t reg) {
        unsigned good = 0;
        for (unsigned b = 0; b < 3; b++) for (unsigned s = 0; s < 2; s++) for (unsigned i = 0; i < 15; i++) {
            const struct Store * st = &s_stores[i];
            uint32_t base = s_bases[b] & 0xffff;
            R16(reg) = base;
            R16(reg + 2) = base;
            st->fn(reg, st->off, s_sources[s]);
            uint32_t lo = R16(reg);
            uint32_t hi = R16(reg + 2);
            uint32_t bus = onBus(s_sources[s], st->shift);
            uint32_t wantLo = st->half == 0 || st->half == 2 ? bus & 0xffff : base;
            uint32_t wantHi = st->half == 1 || st->half == 2 ? bus >> 16 : base;
            int lost = st->half == 2 && lo == base && lo != wantLo;
            s_missedLow += lost;
            if ((lo == wantLo || lost) && hi == wantHi) { good++; continue; }
            ramsyscall_printf("%08x %s+%d of %08x over %04x: %04x %04x, expected %04x %04x\n", reg, st->name, st->off, s_sources[s], base, lo, hi, wantLo, wantHi);
        }
        return good;
    }

    static uint32_t s_memctrl[9];
    static void memctrlSave() {
        for (unsigned i = 0; i < 9; i++) s_memctrl[i] = R32(A_MEMCTRL + 4 * i);
    }
    static void memctrlRestore() {
        for (unsigned i = 0; i < 9; i++) R32(A_MEMCTRL + 4 * i) = s_memctrl[i];
        (void)R32(A_MEMCTRL);
    }

    // The two halfword registers in the word at `reg` after every store there,
    // from a source that never sets the reset bit of SIO_CTRL. The acknowledge
    // bit reads 0. Nothing is printed or asserted before the port is back as it
    // was, since the output of the test can go through SIO1.
    static uint16_t s_halves[15][2];
    static void sioStores(uint32_t reg, uint32_t source, uint16_t lo, uint16_t hi) {
        for (unsigned i = 0; i < 15; i++) {
            R16(reg + 2) = hi;
            R16(reg) = lo;
            s_stores[i].fn(reg, s_stores[i].off, source);
            s_halves[i][0] = R16(reg);
            s_halves[i][1] = R16(reg + 2);
        }
    }
    static unsigned sioGood(uint32_t reg, uint32_t source, uint16_t lo, uint16_t hi, uint16_t loMask, uint16_t hiMask) {
        unsigned good = 0;
        for (unsigned i = 0; i < 15; i++) {
            uint32_t bus = onBus(source, s_stores[i].shift);
            unsigned upper = s_stores[i].off >= 2 && s_stores[i].fn != rw_swl;
            uint16_t wantLo = upper ? lo : bus & loMask;
            uint16_t wantHi = upper ? (bus >> 16) & hiMask : hi;
            if (s_halves[i][0] == wantLo && s_halves[i][1] == wantHi) { good++; continue; }
            ramsyscall_printf("%08x %s+%d of %08x: %04x %04x, expected %04x %04x\n", reg, s_stores[i].name, s_stores[i].off, source, s_halves[i][0], s_halves[i][1], wantLo, wantHi);
        }
        return good;
    }

    static void pause(int n) { while (n-- > 0) __asm__ volatile("nop"); }

    static void sio1Drain() {
        for (int i = 0; i < 1000000 && !(R32(0xbf801054) & 4); i++);
        pause(20000);
    }

    // Runs in KSEG1: sets the cache control register to its usual value, does
    // the store, reads the register and sets it back.
    static __attribute__((noinline)) uint32_t bccStore(StoreFn fn, uint32_t off, uint32_t value) {
        fn = (StoreFn)((uint32_t)fn | 0xa0000000);
        R32(A_BCC) = 0x0001e988;
        fn(A_BCC, off, value);
        uint32_t got = R32(A_BCC);
        R32(A_BCC) = 0x0001e988;
        return got;
    }

    static unsigned s_traps;
    static uint32_t s_cause;
    static uint32_t s_badVaddr;
    static uint32_t skipStore(uint32_t * regs, uint32_t from) {
        uint32_t epc;
        __asm__ volatile("mfc0 %0, $13\nnop\nmfc0 %1, $8\nnop\nmfc0 %2, $14\nnop" : "=&r"(s_cause), "=&r"(s_badVaddr), "=&r"(epc));
        s_traps++;
        return epc + 4;
    }

    static int s_interruptsWereEnabled;
    static uint32_t s_oldIMASK;
    static uint32_t s_oldDPCR;
    static uint16_t s_oldSpu[4];
)

CESTER_BEFORE_ALL(partial_writes,
    s_interruptsWereEnabled = enterCriticalSection();
    s_oldIMASK = R32(A_IMASK);
    s_oldDPCR = R32(A_DPCR);
    s_oldSpu[0] = R16(0xbf801d80);
    s_oldSpu[1] = R16(0xbf801d82);
    s_oldSpu[2] = R16(0xbf801c00);
    s_oldSpu[3] = R16(0xbf801c02);
    R16(A_SPUCNT) = R16(A_SPUCNT) & ~0x4000; // muted
    installExceptionHandlers(skipStore);
    syscall_flushCache();
)

CESTER_AFTER_ALL(partial_writes,
    uninstallExceptionHandlers();
    syscall_flushCache();
    R16(0xbf801d80) = s_oldSpu[0];
    R16(0xbf801d82) = s_oldSpu[1];
    R16(0xbf801c00) = s_oldSpu[2];
    R16(0xbf801c02) = s_oldSpu[3];
    R32(A_DPCR) = s_oldDPCR;
    R32(A_IMASK) = s_oldIMASK;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_BEFORE_EACH(partial_writes, testname, testindex,
    s_traps = 0;
    s_cause = 0;
    s_badVaddr = 0;
)

// The control: a word store works on every register used here.
CESTER_TEST(word_stores, partial_writes,
    for (unsigned b = 0; b < 3; b++) {
        rw_sw(A_DPCR, 0, s_bases[b]);
        rw_sw(A_IMASK, 0, s_bases[b]);
        uint32_t dpcr = R32(A_DPCR);
        uint32_t imask = R32(A_IMASK) & 0x7ff;
        cester_assert_uint_eq(s_bases[b], dpcr);
        cester_assert_uint_eq(s_bases[b] & 0x7ff, imask);
    }
    R32(A_DPCR) = s_oldDPCR;
    R32(A_IMASK) = 0;
)

CESTER_MAYBE_TEST(dpcr_takes_the_whole_word, partial_writes,
    unsigned good = fullWords(A_DPCR, 0xffffffff);
    R32(A_DPCR) = s_oldDPCR;
    cester_assert_uint_eq(90, good);
    cester_assert_uint_eq(0, s_traps);
)

// Only bits 0-10 exist. Bits 11-15 read 0.
CESTER_MAYBE_TEST(imask_takes_the_whole_word, partial_writes,
    unsigned good = fullWords(A_IMASK, 0x7ff);
    R32(A_IMASK) = 0xffffffff;
    uint32_t ones = R32(A_IMASK) & 0xffff;
    R32(A_IMASK) = 0;
    cester_assert_uint_eq(90, good);
    cester_assert_uint_eq(0x07ff, ones);
    cester_assert_uint_eq(0, s_traps);
)

CESTER_MAYBE_TEST(spu_takes_one_halfword, partial_writes,
    s_missedLow = 0;
    unsigned volume = spuHalves(0xbf801d80);
    unsigned voice = spuHalves(0xbf801c00);
    ramsyscall_printf("4-byte SPU stores with the lower half lost: %d of 36\n", s_missedLow);
    cester_assert_uint_eq(90, volume);
    cester_assert_uint_eq(90, voice);
    cester_assert_uint_eq(0, s_traps);
)

// A misaligned sh traps before it reaches the bus. The aligned sh in between
// shows that a store would have changed the register.
CESTER_MAYBE_TEST(misaligned_sh_changes_nothing, partial_writes,
    static const uint32_t regs[2] = {A_DPCR, A_IMASK};
    static const uint32_t kept[2] = {0x07654321, 0x0321};
    static const uint32_t written[2] = {0xccdd0000, 0x0000};
    for (unsigned r = 0; r < 2; r++) {
        uint32_t mask = r ? 0xffff : 0xffffffff;
        for (uint32_t off = 1; off < 4; off++) {
            unsigned before = s_traps;
            R32(regs[r]) = 0x07654321;
            rw_sh(regs[r], off, 0xaabbccdd);
            uint32_t got = R32(regs[r]) & mask;
            unsigned traps = s_traps - before;
            if (off == 2) {
                cester_assert_uint_eq(0, traps);
                cester_assert_uint_eq(written[r], got);
                continue;
            }
            uint32_t code = (s_cause >> 2) & 31;
            uint32_t bad = s_badVaddr;
            cester_assert_uint_eq(1, traps);
            cester_assert_uint_eq(5, code);
            cester_assert_uint_eq(regs[r] + off, bad);
            cester_assert_uint_eq(kept[r], got);
        }
    }
    R32(A_DPCR) = s_oldDPCR;
    R32(A_IMASK) = 0;
)

// 1F8010F8h and 1F8010FCh ignore every store. DPCR, in the same 16 bytes,
// takes the same values.
CESTER_MAYBE_TEST(f8_fc_ignore_stores, partial_writes,
    static const uint32_t values[3] = {0x00000000, 0xffffffff, 0x12345678};
    uint32_t f8 = R32(A_F8);
    uint32_t fc = R32(A_FC);
    ramsyscall_printf("1F8010F8h=%08x 1F8010FCh=%08x\n", f8, fc);
    for (unsigned i = 0; i < 3; i++) for (unsigned s = 0; s < 15; s++) {
        s_stores[s].fn(A_F8, s_stores[s].off, values[i]);
        s_stores[s].fn(A_FC, s_stores[s].off, values[i]);
        s_stores[s].fn(A_DPCR, s_stores[s].off, values[i]);
        uint32_t dpcr = R32(A_DPCR);
        R32(A_DPCR) = s_oldDPCR;
        uint32_t f8After = R32(A_F8);
        uint32_t fcAfter = R32(A_FC);
        cester_assert_uint_eq(f8, f8After);
        cester_assert_uint_eq(fc, fcAfter);
        cester_assert_uint_eq(onBus(values[i], s_stores[s].shift), dpcr);
    }
    cester_assert_uint_eq(0, s_traps);
)

// Bits 24-30 of 1F8010F8h depend on the priorities in DPCR. Equal priorities
// are left out here: with those the bits also depend on earlier transfers.
CESTER_MAYBE_TEST(f8_top_byte_follows_dpcr, partial_writes,
    static const uint32_t dpcr[2] = {0x07654321, 0x12345678};
    static const uint32_t top[2] = {0x0b, 0x17};
    uint32_t low = R32(A_F8) & 0xffffff;
    for (unsigned i = 0; i < 2; i++) {
        R32(A_DPCR) = dpcr[i];
        uint32_t f8 = R32(A_F8);
        R32(A_DPCR) = s_oldDPCR;
        cester_assert_uint_eq((top[i] << 24) | low, f8);
    }
)

// The memory control registers. The low 5 bits of every source byte are small,
// so that no size field opens a window over the I/O registers, and the two
// movable windows are at their smallest while their base is changed.
CESTER_MAYBE_TEST(memctrl_takes_the_whole_word, partial_writes,
    static const uint32_t masks[9] = {0x00ffffff, 0x00ffffff, 0xaf1fffff, 0x2f1fffff, 0x2f1fffff,
                                      0x2f1fffff, 0x2f1fffff, 0x2f1fffff, 0x0003ffff};
    static const uint32_t sources[2] = {0xa2c3e481, 0x4d6a8ba8};
    static const uint32_t bases[2] = {0x00000000, 0x2b0a0f44};
    static uint32_t got[9][2][2][15];
    memctrlSave();
    for (unsigned r = 0; r < 9; r++) for (unsigned s = 0; s < 2; s++) for (unsigned b = 0; b < 2; b++) for (unsigned i = 0; i < 15; i++) {
        uint32_t reg = A_MEMCTRL + 4 * r;
        if (r < 2) {
            R32(A_MEMCTRL + 0x08) = s_memctrl[2] & ~0x1f0000;
            R32(A_MEMCTRL + 0x1c) = s_memctrl[7] & ~0x1f0000;
        }
        R32(reg) = bases[b];
        s_stores[i].fn(reg, s_stores[i].off, sources[s]);
        got[r][s][b][i] = R32(reg);
        memctrlRestore();
    }
    unsigned good = 0;
    for (unsigned r = 0; r < 9; r++) for (unsigned s = 0; s < 2; s++) for (unsigned b = 0; b < 2; b++) for (unsigned i = 0; i < 15; i++) {
        uint32_t want = (onBus(sources[s], s_stores[i].shift) & masks[r]) | (r < 2 ? 0x1f000000 : 0);
        if (got[r][s][b][i] == want) { good++; continue; }
        ramsyscall_printf("%08x %s+%d of %08x over %08x: %08x, expected %08x\n", A_MEMCTRL + 4 * r, s_stores[i].name, s_stores[i].off, sources[s], bases[b], got[r][s][b][i], want);
    }
    cester_assert_uint_eq(9 * 2 * 2 * 15, good);
    cester_assert_uint_eq(0, s_traps);
)

// 1F801060h, aligned: bits 8-11 come from the source register, not from the
// byte that is stored. Bits 0-7 stay as they are. The value written keeps the
// first 2MB of RAM in place. The unaligned stores are in bus/memctrl-map: they
// clear bits 0-7, and without bit 3 RAM cannot be read on some consoles.
CESTER_TEST(ram_size_takes_the_whole_word, partial_writes,
    uint32_t old = R32(A_RAM_SIZE) & 0xffff;
    uint32_t value = (old & 0xf0ff) | 0x0c00;
    uint32_t got[3];
    static const StoreFn fns[3] = {rw_sw, rw_sh, rw_sb};
    for (unsigned i = 0; i < 3; i++) {
        fns[i](A_RAM_SIZE, 0, value);
        got[i] = R32(A_RAM_SIZE) & 0xffff;
        R32(A_RAM_SIZE) = old;
    }
    uint32_t after = R32(A_RAM_SIZE) & 0xffff;
    cester_assert_uint_ne(old, value);
    cester_assert_uint_eq(old, after);
    cester_assert_uint_eq(value, got[0]);
    cester_assert_uint_eq(value, got[1]);
    cester_assert_uint_eq(value, got[2]);
)

// SIO_MODE and SIO_CTRL share a word, and so do 1F80104Ch and SIO_BAUD. A store
// reaches one of the two halves, picked by address bit 1, and that half takes
// its 16 bits of the shifted word. A 4-byte store does not reach the upper one.
CESTER_MAYBE_TEST(sio0_takes_halfwords, partial_writes,
    static const uint32_t sources[2] = {0x1a0d3a0c, 0x05210313};
    uint16_t mode = R16(0xbf801048);
    uint16_t ctrl = R16(0xbf80104a);
    uint16_t baud = R16(0xbf80104e);
    for (unsigned s = 0; s < 2; s++) {
        sioStores(0xbf801048, sources[s], 0x0000, 0x0000);
        // Bit 2 of SIO_CTRL can go back to 0 by itself.
        for (unsigned i = 0; i < 15; i++) s_halves[i][1] &= ~4;
        unsigned good = sioGood(0xbf801048, sources[s], 0, 0, 0x013f, 0x3f2b);
        cester_assert_uint_eq(15, good);
        sioStores(0xbf80104c, sources[s], 0x0000, 0x1234);
        good = sioGood(0xbf80104c, sources[s], 0, 0x1234, 0x0000, 0xffff);
        cester_assert_uint_eq(15, good);
    }
    R16(0xbf80104a) = ctrl;
    R16(0xbf801048) = mode;
    R16(0xbf80104e) = baud;
)

// The status registers are read only.
CESTER_MAYBE_TEST(sio_stat_ignores_stores, partial_writes,
    // The transmitter bits change while SIO1 still sends the last output.
    sio1Drain();
    for (unsigned port = 0; port < 2; port++) {
        uint32_t reg = 0xbf801044 + port * 0x10;
        uint32_t before = R32(reg) & 0x3ff;
        R32(reg) = 0;
        uint32_t zero = R32(reg) & 0x3ff;
        R32(reg) = 0xffffffff;
        uint32_t ones = R32(reg) & 0x3ff;
        cester_assert_uint_eq(before, zero);
        cester_assert_uint_eq(before, ones);
        cester_assert_uint_ne(0, before);
        cester_assert_uint_ne(0x3ff, before);
    }
)

CESTER_MAYBE_TEST(sio1_takes_halfwords, partial_writes,
    static const uint32_t sources[2] = {0x1a0d3a0c, 0x05210313};
    static uint16_t kept[2][15][2];
    sio1Drain();
    uint16_t mode = R16(0xbf801058);
    uint16_t ctrl = R16(0xbf80105a);
    for (unsigned s = 0; s < 2; s++) {
        sioStores(0xbf801058, sources[s], 0x0000, 0x0000);
        for (unsigned i = 0; i < 15; i++) for (unsigned h = 0; h < 2; h++) kept[s][i][h] = s_halves[i][h];
    }
    R16(0xbf80105a) = 0;
    R16(0xbf801058) = mode;
    R16(0xbf80105a) = ctrl;
    pause(20000);
    for (unsigned s = 0; s < 2; s++) {
        for (unsigned i = 0; i < 15; i++) for (unsigned h = 0; h < 2; h++) s_halves[i][h] = kept[s][i][h];
        unsigned good = sioGood(0xbf801058, sources[s], 0, 0, 0x00ff, 0x1f2f);
        cester_assert_uint_eq(15, good);
    }
)

// 1F801824h is write only. Bit 31 of what arrives resets the MDEC, which was
// left waiting for parameters, and bit 30 sets its input request.
CESTER_MAYBE_TEST(mdec1_takes_the_whole_word, partial_writes,
    unsigned resets = 0;
    unsigned requests = 0;
    unsigned good = 0;
    for (unsigned v = 0; v < 2; v++) for (unsigned lane = 0; lane < 4; lane++) for (unsigned i = 0; i < 15; i++) {
        uint32_t value = (v ? 0x60000000 : 0x80000000) >> (lane * 8);
        uint32_t bus = onBus(value, s_stores[i].shift);
        R32(A_MDEC1) = 0x80000000;
        pause(100);
        R32(A_MDEC1) = 0;
        pause(20);
        R32(A_MDEC0) = 0x3000000f;
        pause(100);
        uint32_t before = R32(A_MDEC1);
        s_stores[i].fn(A_MDEC1, s_stores[i].off, value);
        pause(100);
        uint32_t status = R32(A_MDEC1);
        uint32_t want = bus & 0x80000000 ? 0x80040000 : bus & 0x40000000 ? 0xb404000e : 0xa404000e;
        resets += status == 0x80040000;
        requests += status == 0xb404000e;
        if (before == 0xa404000e && status == want) { good++; continue; }
        ramsyscall_printf("MDEC1 %s+%d of %08x: %08x -> %08x, expected %08x\n", s_stores[i].name, s_stores[i].off, value, before, status, want);
    }
    R32(A_MDEC1) = 0x80000000;
    pause(100);
    cester_assert_uint_eq(120, good);
    // 5 stores put the word on the bus unshifted, and 2 or 3 shift it by one,
    // two or three bytes
    cester_assert_uint_eq(12, resets);
    cester_assert_uint_eq(12, requests);
)

// FFFE0130h takes the whole source register from a store to its own address,
// whatever the width, and ignores the ones to the three bytes after it. The
// values keep the bus enabled, and would show in the register if the store
// reached it, as a byte, a halfword or a shifted word.
CESTER_MAYBE_TEST(bcc_takes_aligned_stores_only, partial_writes,
    uint32_t (*store)(StoreFn, uint32_t, uint32_t) = (uint32_t (*)(StoreFn, uint32_t, uint32_t))((uint32_t)bccStore | 0xa0000000);
    static const uint32_t values[3] = {0x0001e188, 0xfffde188, 0x0002e988};
    for (unsigned i = 0; i < 3; i++) {
        uint32_t word = store(rw_sw, 0, values[i]);
        uint32_t half = store(rw_sh, 0, values[i]);
        uint32_t byte = store(rw_sb, 0, values[i]);
        cester_assert_uint_eq(values[i], word);
        cester_assert_uint_eq(values[i], half);
        cester_assert_uint_eq(values[i], byte);
    }
    uint32_t b1 = store(rw_sb, 1, 0x000001e1);
    uint32_t b2 = store(rw_sb, 2, 0x00000025);
    uint32_t b3 = store(rw_sb, 3, 0x00000001);
    uint32_t h2 = store(rw_sh, 2, 0x00000025);
    cester_assert_uint_eq(0x0001e988, b1);
    cester_assert_uint_eq(0x0001e988, b2);
    cester_assert_uint_eq(0x0001e988, b3);
    cester_assert_uint_eq(0x0001e988, h2);
)
