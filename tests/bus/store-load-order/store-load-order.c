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

/* Loads right behind stores that are still in the CPU's write queue.
 *
 * Stores are queued in every segment. What a load does then depends on the
 * segment of the load: through KUSEG and KSEG0 it goes ahead of the queued
 * stores, through KSEG1 it waits until they are all done. A load near a queued
 * store waits for that store in every segment.
 *
 * Each sequence is written into RAM and run twice in a row: first on dummy RAM
 * addresses, to get it into the i-cache, then on the real ones. Three halfword
 * stores to an SPU register, 8 cycles each, keep the queue busy.
 */

CESTER_BODY(
#define R32(a) (*(volatile uint32_t *)(a))
#define R16(a) (*(volatile uint16_t *)(a))
#define R8(a) (*(volatile uint8_t *)(a))

    enum { V0 = 2, V1 = 3, A0 = 4, A1 = 5, A3 = 7, SLOW = 8, STORE = 9, VALUE = 10, LOAD = 11, TIMER = 12 };

    static uint32_t s_code[512] __attribute__((aligned(2048)));
    static uint32_t s_dummy[64];
    static uint32_t s_ram[64] __attribute__((aligned(256)));
    static uint32_t * s_pc;

    static void op(uint32_t opcode) { *s_pc++ = opcode; }
    static void imm(uint32_t major, uint32_t rs, uint32_t rt, uint32_t v) { op((major << 26) | (rs << 21) | (rt << 16) | (v & 0xffff)); }
    static void nops(unsigned n) { while (n--) op(0); }
    static void use(uint32_t reg) { op((reg << 21) | 0x21); }

    // slow = number of stores to the SPU, store = the store to look at, gap =
    // nops between it and the load, tail = nops after the load.
    static void build(unsigned slow, int store, unsigned gap, int load, unsigned tail) {
        s_pc = s_code;
        imm(9, 0, A3, 1);                                      // addiu a3, zero, 1
        for (unsigned i = 0; i < 5; i++) imm(0x23, A0, SLOW + i, i * 4);
        nops(60);
        imm(0x23, TIMER, V0, 0);                               // lw v0, 0(timer)
        nops(1);
        use(V0);
        nops(2);
        for (unsigned i = 0; i < slow; i++) imm(0x29, SLOW, 0, 0);
        if (store) imm(0x2b, STORE, VALUE, 0);
        nops(gap);
        if (load) imm(0x23, LOAD, V1, 0); else nops(1);
        nops(1);
        if (load) use(V1); else nops(1);
        nops(tail);
        imm(0x23, TIMER, A1, 0);                               // lw a1, 0(timer)
        nops(1);
        op((A1 << 21) | (V0 << 16) | (V0 << 11) | 0x23);       // subu v0, a1, v0
        imm(9, A0, A0, 20);
        imm(5, A3, 0, (s_code + 1) - (s_pc + 1));              // bne a3, zero, again
        imm(9, A3, A3, 0xffff);
        op(0x03e00008);                                        // jr ra
        nops(1);
        syscall_flushCache();
    }

    static uint32_t s_ticks;
    static uint32_t run(uint32_t slow, uint32_t store, uint32_t value, uint32_t load) {
        uint32_t dummy = (uint32_t)s_dummy;
        uint32_t in[10] = {dummy, dummy, 0, dummy, 0xbf801120, slow, store, value, load, 0xbf801120};
        uint64_t r = ((uint64_t(*)(uint32_t *))s_code)(in);
        s_ticks = r & 0xffff;
        return r >> 32;
    }
    // Three stores of 1111h, 2222h and 3333h to the SPU, then two loads. Nothing
    // answers at 1FA00000h, so a load there returns what the last access to go
    // over the bus has left on it. The first load is in bits 0-15 of the result.
    static uint32_t twoLoadsBehindThreeStores(uint32_t segment) {
        s_pc = s_code;
        imm(9, 0, A3, 1);
        for (unsigned i = 0; i < 5; i++) imm(0x23, A0, SLOW + i, i * 4);
        for (unsigned i = 0; i < 3; i++) imm(9, 0, 13 + i, 0x1111 * (i + 1));
        nops(60);
        for (unsigned i = 0; i < 3; i++) imm(0x29, SLOW, 13 + i, 0);
        imm(0x25, LOAD, V1, 0);
        imm(0x25, LOAD, V0, 0);
        nops(2);
        op((V0 << 16) | (V0 << 11) | (16 << 6));               // sll v0, v0, 16
        op((V0 << 21) | (V1 << 16) | (V1 << 11) | 0x25);       // or v1, v0, v1
        imm(9, A0, A0, 20);
        imm(5, A3, 0, (s_code + 1) - (s_pc + 1));
        imm(9, A3, A3, 0xffff);
        op(0x03e00008);
        nops(1);
        syscall_flushCache();
        return run(0x1f801c08 | segment, 0, 0, 0x1fa00000 | segment);
    }
    static uint32_t fastestWithStore(uint32_t slow, uint32_t store, uint32_t load) {
        uint32_t best = 0xffff;
        for (unsigned i = 0; i < 20; i++) {
            run(slow, store, 0, load);
            if (s_ticks < best) best = s_ticks;
        }
        return best;
    }
    static uint32_t fastest(uint32_t slow, uint32_t load) { return fastestWithStore(slow, 0, load); }

#define SPU_REG 0x1f801c08
#define DEV8_REG 0x1f802050
    static uint32_t s_slow = SPU_REG;
#define SEGMENTS 3
#define KSEG1 2
    static const uint32_t s_segments[SEGMENTS] = {0x00000000, 0x80000000, 0xa0000000};

    /* What the load returned: 0 = the value from before the store, 1 = the one
     * from after it, 2 = neither. */
    struct Pair {
        uint32_t store;
        uint32_t before;
        uint32_t after;
        uint32_t load;
        uint32_t mask;
        uint32_t seenBefore;
        uint32_t seenAfter;
    };
    static unsigned saw(const struct Pair * p, unsigned slow, unsigned gap, uint32_t storeSegment, uint32_t loadSegment) {
        uint32_t got = 0;
        build(slow, 1, gap, 1, 0);
        for (unsigned i = 0; i < 4; i++) {
            R32(p->store | 0xa0000000) = p->before;
            (void)R32(p->store | 0xa0000000);
            got = run(s_slow | storeSegment, p->store | storeSegment, p->after, p->load | loadSegment) & p->mask;
            R32(p->store | 0xa0000000) = p->before;
            unsigned which = got == p->seenBefore ? 0 : got == p->seenAfter ? 1 : 2;
            if (i == 3) return which;
            if (which == 2) break;
        }
        ramsyscall_printf("store %08x load %08x: unexpected value %08x\n", p->store | storeSegment, p->load | loadSegment, got);
        return 2;
    }

    // Store and load in blocks far from each other.
    static void checkFarPair(const struct Pair * p, const char * name, unsigned later) {
        for (unsigned s = 0; s < SEGMENTS; s++) {
            uint32_t segment = s_segments[s];
            unsigned alone = saw(p, 0, 0, segment, segment);
            unsigned behind = saw(p, 3, 0, segment, segment);
            unsigned settled = saw(p, 3, later, segment, segment);
            unsigned mixed = saw(p, 3, 0, 0, segment);
            ramsyscall_printf("%s segment %08x: alone %d, behind 3 stores %d, %d nops later %d, store through KUSEG %d\n", name, segment, alone, behind, later, settled, mixed);
            cester_assert_uint_eq(1, alone);
            cester_assert_uint_eq(1, settled);
            cester_assert_uint_eq(s == KSEG1, behind);
            cester_assert_uint_eq(s == KSEG1, mixed);
        }
    }

    // Store and load at the same address, through every pair of segments.
    static void checkSamePlace(const struct Pair * p) {
        for (unsigned s = 0; s < SEGMENTS; s++) for (unsigned l = 0; l < SEGMENTS; l++) {
            unsigned behind = saw(p, 3, 0, s_segments[s], s_segments[l]);
            cester_assert_uint_eq(1, behind);
        }
    }

    static int s_interruptsWereEnabled;
    static uint32_t s_oldIMASK;
    static uint32_t s_oldMode;
    static uint32_t s_oldTarget;
    static uint32_t s_oldComDelay;
)

CESTER_BEFORE_ALL(store_load_order,
    s_interruptsWereEnabled = enterCriticalSection();
    s_oldIMASK = R32(0xbf801074);
    R32(0xbf801074) = 0;
    s_oldMode = R32(0xbf801124) & 0x3ff;
    s_oldTarget = R32(0xbf801128) & 0xffff;
    // The time of a store to the external bus depends on it, and a program
    // started from a disc finds another value there.
    s_oldComDelay = R32(0xbf801020);
    R32(0xbf801020) = 0x00031125;
    R32(0xbf801124) = 0;
)

CESTER_AFTER_ALL(store_load_order,
    R32(0xbf801020) = s_oldComDelay;
    R32(0xbf801128) = s_oldTarget;
    R32(0xbf801124) = s_oldMode;
    R32(0xbf801074) = s_oldIMASK;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

// 8 nops cost 8 cycles behind nothing, and none while three stores drain, as
// the CPU runs on. The same in all three segments.
CESTER_MAYBE_TEST(stores_are_queued_in_every_segment, store_load_order,
    uint32_t t[4][SEGMENTS];
    for (unsigned i = 0; i < 4; i++) {
        build(i < 2 ? 0 : 3, 0, 0, 0, i & 1 ? 8 : 0);
        for (unsigned s = 0; s < SEGMENTS; s++) t[i][s] = fastest(SPU_REG | s_segments[s], (uint32_t)s_ram);
    }
    for (unsigned s = 0; s < SEGMENTS; s++) {
        ramsyscall_printf("segment %08x: no stores %d, +8 nops %d; 3 stores %d, +8 nops %d\n", s_segments[s], t[0][s], t[1][s], t[2][s], t[3][s]);
        cester_assert_uint_eq(12, t[0][s]);
        cester_assert_uint_eq(20, t[1][s]);
        cester_assert_uint_eq(23, t[2][s]);
        cester_assert_uint_eq(23, t[3][s]);
    }
)

// The same load is 7 or 8 cycles slower through KSEG1 with three stores queued,
// and takes the same time with none.
CESTER_MAYBE_TEST(only_kseg1_loads_wait_for_the_queue, store_load_order,
    static const uint32_t loads[4] = {0x1f801070, 0, 0x1fc00000, 0x1f801dac};
    static const uint32_t extra[4] = {7, 8, 8, 8};
    for (unsigned i = 0; i < 4; i++) {
        uint32_t load = loads[i] ? loads[i] : (uint32_t)s_ram & 0x1fffffff;
        uint32_t t[2][SEGMENTS];
        for (unsigned q = 0; q < 2; q++) {
            build(q * 3, 0, 0, 1, 0);
            for (unsigned s = 0; s < SEGMENTS; s++) t[q][s] = fastest(SPU_REG | s_segments[s], load | s_segments[s]);
        }
        ramsyscall_printf("load %08x: no stores %d %d %d, 3 stores %d %d %d\n", load, t[0][0], t[0][1], t[0][2], t[1][0], t[1][1], t[1][2]);
        cester_assert_uint_eq(t[0][0], t[0][1]);
        cester_assert_uint_eq(t[0][0], t[0][2]);
        cester_assert_uint_eq(t[1][0], t[1][1]);
        cester_assert_uint_eq(t[1][0] + extra[i], t[1][2]);
    }
)

// What holds a KUSEG load is a queued store in the same 64 bytes, counted from a
// multiple of 64. Held means as slow as through KSEG1.
CESTER_MAYBE_TEST(kuseg_loads_wait_for_a_store_in_the_same_64_bytes, store_load_order,
    static const uint32_t stores[2] = {0x34, 0x44};
    static const uint32_t loads[6] = {0x00, 0x3c, 0x40, 0x7c, 0x80, 0xc0};
    uint32_t ram = (uint32_t)s_ram & 0x1fffffff;
    for (unsigned i = 0; i < 2; i++) for (unsigned l = 0; l < 6; l++) {
        unsigned same = (stores[i] & ~63) == (loads[l] & ~63);
        build(3, 0, 0, 1, 0);
        uint32_t spu = fastest(0xbf801c00 + stores[i], 0xbf801c00 + loads[l]) - fastest(0x1f801c00 + stores[i], 0x1f801c00 + loads[l]);
        build(2, 1, 0, 1, 0);
        uint32_t mem = fastestWithStore(0xbf801c08, 0xa0000000 | (ram + stores[i]), 0xa0000000 | (ram + loads[l])) - fastestWithStore(0x1f801c08, ram + stores[i], ram + loads[l]);
        cester_assert_uint_eq(same ? 0 : 8, spu);
        cester_assert_uint_eq(same ? 0 : 6, mem);
    }
)

// Without a cartridge the undriven bus reads as FFFFh, which hides the order.
#ifndef EMPTY_EXPANSION_PORT
// Both ends on the external bus. Through KUSEG and KSEG0 it carries store, store,
// load, store, load. Through KSEG1 the three stores come first. Nothing drives the
// bus in the loads, and on one console the upper byte had changed (3E22h for
// 2222h), so only the lower one is compared.
CESTER_MAYBE_TEST(order_on_the_external_bus, store_load_order,
    for (unsigned s = 0; s < SEGMENTS; s++) {
        uint32_t r = twoLoadsBehindThreeStores(s_segments[s]);
        ramsyscall_printf("segment %08x: first load %04x, second load %04x\n", s_segments[s], r & 0xffff, r >> 16);
        cester_assert_uint_eq(s == KSEG1 ? 0x33 : 0x22, r & 0xff);
        if (s == KSEG1) continue;
        cester_assert_uint_eq(0x33, (r >> 16) & 0xff);
    }
)
#endif

// DEV5 Delay/Size bit 13 decides if a word load from 1F801800h reads that port
// four times or steps through all four. Bits 6 and 7 are set in port 3 of bank 0
// (HINTMSK) and clear in the first port while the drive has nothing to do.
CESTER_MAYBE_TEST(cdrom_load_passes_delay_size_store, store_load_order,
    uint32_t old = R32(0xbf801018);
    R8(0xbf801800) = 0;
    uint32_t mask = R8(0xbf801803) & 0xe0;
    cester_assert_uint_eq(0xe0, mask);
    struct Pair p = {0x1f801018, old & ~0x2000, old | 0x2000, 0x1f801800, 0xc0000000, 0, 0xc0000000};
    checkFarPair(&p, "DEV5>CD-ROM", 32);
    R32(0xbf801018) = old;
)

// The same bit of DEV2 for the BIOS ROM.
CESTER_MAYBE_TEST(rom_load_passes_delay_size_store, store_load_order,
    uint32_t old = R32(0xbf801010);
    R32(0xbf801010) = old | 0x2000;
    uint32_t word = R32(0xbfc00000);
    struct Pair p = {0x1f801010, old | 0x2000, old & ~0x2000, 0x1fc00000, 0xffffffff, word, (word & 0xff) * 0x01010101};
    cester_assert_uint_ne(p.seenBefore, p.seenAfter);
    checkFarPair(&p, "DEV2>ROM", 32);
    R32(0xbf801010) = old;
)

// With DRAM_CTRL set for two 4MB banks, 400000h is in the bank that isn't
// there and reads FFFFFFFFh, instead of a mirror of the first 2MB.
CESTER_MAYBE_TEST(ram_load_passes_dram_ctrl_store, store_load_order,
    uint32_t old = R32(0xbf801060);
    uint32_t phys = (uint32_t)s_ram & 0x1fffff;
    R32(0xa0000000 | phys) = 0x12345678;
    struct Pair p = {0x1f801060, old, (old & ~0xf00) | 0x700, 0x00400000 | phys, 0xffffffff, 0x12345678, 0xffffffff};
    checkFarPair(&p, "DRAM_CTRL>RAM", 32);
    R32(0xbf801060) = old;
)

// Stores to 1F802050h, where no known hardware has a register. They are queued
// like stores to the SPU. Five in a row cost one cycle each, as the first one
// leaves the queue at once and four more fit in it. The sixth has to wait. The
// queue takes 32 cycles for each, a halfword being two byte writes there.
CESTER_MAYBE_TEST(expansion_2_stores_are_queued, store_load_order,
    static const uint8_t drained[2][7] = {{12, 13, 15, 23, 31, 39, 47}, {12, 13, 39, 71, 103, 135, 167}};
    cester_assert_uint_eq(0x0777, R32(0xbf80101c) & 0xffff);
    for (unsigned dev = 0; dev < 2; dev++) for (unsigned s = 0; s < SEGMENTS; s++) {
        uint32_t t[7];
        uint32_t busy[7];
        uint32_t reg = (dev ? DEV8_REG : SPU_REG) | s_segments[s];
        for (unsigned n = 0; n < 7; n++) {
            build(n, 0, 0, 0, 0);
            t[n] = fastest(reg, (uint32_t)s_ram);
            build(n, 0, 0, 0, 256);
            busy[n] = fastest(reg, (uint32_t)s_ram);
        }
        ramsyscall_printf("stores to %08x: 0 to 6 take %d %d %d %d %d %d %d, with 256 nops %d %d %d %d %d %d %d\n", reg,
            t[0], t[1], t[2], t[3], t[4], t[5], t[6], busy[0], busy[1], busy[2], busy[3], busy[4], busy[5], busy[6]);
        for (unsigned n = 0; n < 7; n++) {
            cester_assert_uint_eq(drained[dev][n], t[n]);
            cester_assert_uint_eq(n < 6 ? 268 + n : dev ? 301 : 277, busy[n]);
        }
    }
)

#ifdef EMPTY_EXPANSION_PORT
// Stores to the expansion region at 1F000000h. A cartridge there may take them
// as flash commands, so this only runs where nothing answers: what a load
// returns is then all ones or what the BIOS ROM left on the bus just before.
// They are queued like the others.
CESTER_MAYBE_TEST(expansion_1_stores_are_queued, store_load_order,
    static const uint32_t places[8] = {0, 0x84, 0x5554, 0x10000, 0x20010, 0x30000, 0x40000, 0x60000};
    unsigned driven = 0;
    uint32_t delay = R32(0xbf801008);
    ramsyscall_printf("DEV0 Delay/Size %08x\n", delay);
    for (unsigned i = 0; i < 8; i++) {
        uint32_t left[2];
        uint32_t got[2];
        for (unsigned k = 0; k < 2; k++) {
            left[k] = R32(0xbfc00000 + k * 4);
            got[k] = R32(0xbf000000 + places[i]);
        }
        ramsyscall_printf("load %08x: %08x after %08x, %08x after %08x\n", 0xbf000000 + places[i], got[0], left[0], got[1], left[1]);
        if (got[0] == got[1] && got[0] != 0xffffffff) driven++;
    }
    cester_assert_uint_eq(0, driven);
    if (driven) return;
    // Two byte writes of 17 or 18 cycles for each halfword.
    static const uint8_t drained[7] = {12, 13, 46, 81, 116, 151, 186};
    cester_assert_uint_eq(0x0013243f, delay);
    for (unsigned s = 0; s < SEGMENTS; s++) {
        uint32_t t[7];
        uint32_t busy[7];
        for (unsigned n = 0; n < 7; n++) {
            build(n, 0, 0, 0, 0);
            t[n] = fastest(0x1f030000 | s_segments[s], (uint32_t)s_ram);
            build(n, 0, 0, 0, 256);
            busy[n] = fastest(0x1f030000 | s_segments[s], (uint32_t)s_ram);
        }
        ramsyscall_printf("stores to %08x: 0 to 6 take %d %d %d %d %d %d %d, with 256 nops %d %d %d %d %d %d %d\n", 0x1f030000 | s_segments[s],
            t[0], t[1], t[2], t[3], t[4], t[5], t[6], busy[0], busy[1], busy[2], busy[3], busy[4], busy[5], busy[6]);
        for (unsigned n = 0; n < 7; n++) {
            cester_assert_uint_eq(drained[n], t[n]);
            cester_assert_uint_eq(n < 6 ? 268 + n : 308, busy[n]);
        }
    }
)
#endif

// Loads treat them like any other store: ahead of them through KUSEG and KSEG0,
// behind them through KSEG1.
CESTER_MAYBE_TEST(cdrom_load_passes_expansion_2_stores, store_load_order,
    uint32_t old = R32(0xbf801018);
    R8(0xbf801800) = 0;
    uint32_t mask = R8(0xbf801803) & 0xe0;
    cester_assert_uint_eq(0xe0, mask);
    struct Pair p = {0x1f801018, old & ~0x2000, old | 0x2000, 0x1f801800, 0xc0000000, 0, 0xc0000000};
    s_slow = DEV8_REG;
    checkFarPair(&p, "DEV8, DEV5>CD-ROM", 128);
    s_slow = SPU_REG;
    R32(0xbf801018) = old;
)

CESTER_TEST(load_waits_for_a_store_to_the_same_place, store_load_order,
    struct Pair target = {0x1f801128, 0x1111, 0x2222, 0x1f801128, 0xffff, 0x1111, 0x2222};
    struct Pair ram = {(uint32_t)s_ram & 0x1fffffff, 0x1111, 0x2222, (uint32_t)s_ram & 0x1fffffff, 0xffffffff, 0x1111, 0x2222};
    checkSamePlace(&target);
    checkSamePlace(&ram);
)
