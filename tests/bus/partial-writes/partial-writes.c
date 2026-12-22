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

// Bits 24-30 of 1F8010F8h depend on the priorities in DPCR.
CESTER_MAYBE_TEST(f8_top_byte_follows_dpcr, partial_writes,
    static const uint32_t dpcr[4] = {0x00000000, 0x07654321, 0x12345678, 0x07777777};
    static const uint32_t top[4] = {0x7f, 0x0b, 0x17, 0x7f};
    uint32_t low = R32(A_F8) & 0xffffff;
    for (unsigned i = 0; i < 4; i++) {
        R32(A_DPCR) = dpcr[i];
        uint32_t f8 = R32(A_F8);
        R32(A_DPCR) = s_oldDPCR;
        cester_assert_uint_eq((top[i] << 24) | low, f8);
    }
)
