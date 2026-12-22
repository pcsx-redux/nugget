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
#include "exotic/cester.h"

// clang-format off

#define EXIT_FAILURE 1
/* Code that runs uncached, through KSEG1, right behind stores that are still in
 * the CPU's write queue.
 *
 * Cached code fills the queue with slow stores and calls a small routine, once
 * through the i-cache and once through KSEG1. The time of the call and the
 * order of accesses after it show if the fetch has waited for the queue.
 *
 * Each sequence runs twice in a row, first on dummy RAM addresses, to get it
 * into the i-cache.
 */

CESTER_BODY(
#define R32(a) (*(volatile uint32_t *)(a))
#define R16(a) (*(volatile uint16_t *)(a))
#define R8(a) (*(volatile uint8_t *)(a))

    enum { V0 = 2, V1 = 3, A0 = 4, A1 = 5, A3 = 7, SLOW = 8, STORE = 9, VALUE = 10, LOAD = 11, TIMER = 12, CALL = 13, EVICT = 14, INPUTS = 7, SAVED = 24, RA = 31 };

#define JR_RA 0x03e00008
    /* The main routine, the called routine at +2048, and at +6144 one that
     * takes the same i-cache lines as the called routine. */
    static uint32_t s_code[2048] __attribute__((aligned(4096)));
#define CALLED (s_code + 512)
#define SAME_LINE (s_code + 1536)
#define OTHER_LINE (s_code + 1792)
    static uint32_t s_dummy[64];
    static uint32_t s_ram[64] __attribute__((aligned(256)));
    static uint32_t * s_pc;

    static void op(uint32_t opcode) { *s_pc++ = opcode; }
    static void imm(uint32_t major, uint32_t rs, uint32_t rt, uint32_t v) { op((major << 26) | (rs << 21) | (rt << 16) | (v & 0xffff)); }
    static void nops(unsigned n) { while (n--) op(0); }
    static void use(uint32_t reg) { op((reg << 21) | 0x21); }
    static void call(uint32_t reg) { op((reg << 21) | (RA << 11) | 9); nops(1); }

    // The load (if any), and then the time.
    static void ending(int load) {
        if (load) {
            imm(0x23, LOAD, V1, 0);
            nops(1);
            use(V1);
        }
        imm(0x23, TIMER, A1, 0);                               // lw a1, 0(timer)
    }

    // slow = number of slow stores, store = one more store, load = a load at
    // the end. inside: the called routine has the load and takes the time,
    // after gap nops. Otherwise it only returns and they follow the call.
    static void build(unsigned slow, int store, int inside, unsigned gap, int load) {
        for (unsigned i = 0; i < 2048; i++) s_code[i] = JR_RA * (i & 1 ? 0 : 1);
        s_pc = CALLED;
        nops(gap);
        if (inside) ending(load);
        op(JR_RA);
        nops(1);
        s_pc = s_code;
        imm(9, 0, A3, 1);                                      // addiu a3, zero, 1
        op((RA << 21) | (SAVED << 11) | 0x21);                 // move t8, ra
        uint32_t * again = s_pc;
        for (unsigned i = 0; i < INPUTS; i++) imm(0x23, A0, SLOW + i, i * 4);
        nops(1);
        call(EVICT);
        nops(100);
        imm(0x23, TIMER, V0, 0);                               // lw v0, 0(timer)
        nops(1);
        use(V0);
        nops(2);
        for (unsigned i = 0; i < slow; i++) imm(0x29, SLOW, 0, 0);
        if (store) imm(0x2b, STORE, VALUE, 0);
        call(CALL);
        if (!inside) ending(load);
        nops(1);
        op((A1 << 21) | (V0 << 16) | (V0 << 11) | 0x23);       // subu v0, a1, v0
        imm(9, A0, A0, INPUTS * 4);
        imm(5, A3, 0, again - (s_pc + 1));                     // bne a3, zero, again
        imm(9, A3, A3, 0xffff);
        op((SAVED << 21) | 8);                                 // jr t8
        nops(1);
        syscall_flushCache();
    }

    static uint32_t s_ticks;
    static uint32_t s_slow;
    static uint32_t run(uint32_t called, uint32_t evict, uint32_t store, uint32_t value, uint32_t load, uint32_t timer) {
        uint32_t dummy = (uint32_t)s_dummy;
        uint32_t in[2 * INPUTS] = {dummy, dummy, 0, dummy, timer, called, evict, s_slow, store, value, load, timer, called, evict};
        uint64_t r = ((uint64_t(*)(uint32_t *))s_code)(in);
        s_ticks = r & 0xffff;
        return r >> 32;
    }
    static uint32_t fastest(uint32_t called, uint32_t evict, uint32_t timer) {
        uint32_t best = 0xffff;
        for (unsigned i = 0; i < 40; i++) {
            run(called, evict, 0, 0, (uint32_t)s_ram, timer);
            if (s_ticks < best) best = s_ticks;
        }
        return best;
    }

#define SPU_REG 0x1f801c08
#define DEV8_REG 0x1f802050
    static int s_interruptsWereEnabled;
    static uint32_t s_oldIMASK;
    static uint32_t s_oldMode;

    // jr ra and nop in the BIOS ROM, in one i-cache line away from the code here.
    static uint32_t romReturn(void) {
        for (uint32_t a = 0xbfc00c00; a < 0xbfc60000; a += 4) {
            if ((a & 0xfff) >= 0xc00 && (a & 15) < 12 && R32(a) == JR_RA && R32(a + 4) == 0) return a;
        }
        return 0;
    }
#define KINDS 5
    static uint32_t s_called[KINDS];
    static uint32_t s_evict[KINDS];
    static const char * const s_names[KINDS] = {"cached", "line fill", "KSEG1", "ROM cached", "ROM KSEG1"};
)

CESTER_BEFORE_ALL(fetch_store_order,
    s_interruptsWereEnabled = enterCriticalSection();
    s_oldIMASK = R32(0xbf801074);
    R32(0xbf801074) = 0;
    s_oldMode = R32(0xbf801124) & 0x3ff;
    R32(0xbf801124) = 0;
    uint32_t rom = romReturn();
    uint32_t phys = (uint32_t)CALLED & 0x1fffffff;
    for (unsigned i = 0; i < KINDS; i++) s_evict[i] = (uint32_t)OTHER_LINE;
    s_called[0] = 0x80000000 | phys;
    s_called[1] = 0x80000000 | phys;
    s_evict[1] = (uint32_t)SAME_LINE;
    s_called[2] = 0xa0000000 | phys;
    s_called[3] = rom & ~0x20000000;
    s_called[4] = rom;
    ramsyscall_printf("ROM routine at %08x\n", rom);
)

CESTER_AFTER_ALL(fetch_store_order,
    R32(0xbf801124) = s_oldMode;
    R32(0xbf801074) = s_oldIMASK;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

#define CACHED 0
#define FILL 1
#define UNCACHED 2
#define ROM_CACHED 3
#define ROM_UNCACHED 4
CESTER_BODY(
    // Times with 0 to 5 slow stores in front. The routine takes the time
    // itself, except for the one in the ROM.
    static void timesOf(unsigned kind, unsigned gap, uint32_t timer, uint32_t * t) {
        for (unsigned n = 0; n < 6; n++) {
            build(n, 0, kind < ROM_CACHED, gap, 0);
            t[n] = fastest(s_called[kind], s_evict[kind], timer);
        }
        ramsyscall_printf("%s, %d nops, timer at %08x: 0 to 5 stores %d %d %d %d %d %d\n", s_names[kind], gap, timer, t[0], t[1], t[2], t[3], t[4], t[5]);
    }

    // Bit n is set if the load in the routine saw the DEV5 setting from before
    // the last store, with n slow stores in front of that one. Bit 7: neither.
    static unsigned oldSettingSeen(unsigned kind, unsigned gap) {
        uint32_t old = R32(0xbf801018);
        unsigned seen = 0;
        for (unsigned n = 0; n < 6; n++) {
            build(n, 1, kind < ROM_CACHED, gap, 1);
            R32(0xbf801018) = old & ~0x2000;
            (void)R32(0xbf801018);
            uint32_t v = run(s_called[kind], s_evict[kind], 0x1f801018, old | 0x2000, 0x1f801800, 0x1f801120) >> 30;
            R32(0xbf801018) = old;
            seen |= v == 0 ? 1 << n : v == 3 ? 0 : 0x80;
        }
        ramsyscall_printf("%s, %d nops: old setting seen %02x\n", s_names[kind], gap, seen);
        return seen;
    }

    static void checkTimes(const uint8_t * expected, const uint32_t * t) {
        for (unsigned n = 0; n < 6; n++) cester_assert_uint_eq(expected[n], t[n]);
    }

)

// The slow stores are halfwords to 1F802050h, 32 cycles each. No known hardware
// has a register there. A timer load through KUSEG goes ahead of the queue, one
// through KSEG1 waits for it. Cached code has done the load through KUSEG after
// one store, whatever is queued behind it.
CESTER_MAYBE_TEST(cached_code, fetch_store_order,
    static const uint8_t kuseg[6] = {11, 12, 39, 39, 39, 39};
    static const uint8_t kseg1[6] = {11, 12, 39, 71, 103, 135};
    uint32_t t[6];
    s_slow = DEV8_REG;
    cester_assert_uint_eq(0x0777, R32(0xbf80101c) & 0xffff);
    timesOf(CACHED, 0, 0x1f801120, t);
    checkTimes(kuseg, t);
    timesOf(CACHED, 0, 0xbf801120, t);
    checkTimes(kseg1, t);
)

// The same code uncached. Each opcode fetched waits for one store and then goes
// ahead of the rest. The routine is lw, jr and nop, and all three are fetched
// before the load is done. So the load comes behind three more stores, but still
// ahead of the fifth. With a nop in front there are four fetches, and by then
// the queue is empty: both timer loads give the same.
CESTER_MAYBE_TEST(uncached_code, fetch_store_order,
    static const uint8_t kuseg[6] = {25, 27, 49, 81, 107, 107};
    static const uint8_t kseg1[6] = {25, 27, 49, 81, 107, 135};
    static const uint8_t oneMore[6] = {31, 33, 55, 87, 113, 139};
    uint32_t t[6];
    s_slow = DEV8_REG;
    timesOf(UNCACHED, 0, 0x1f801120, t);
    checkTimes(kuseg, t);
    timesOf(UNCACHED, 0, 0xbf801120, t);
    checkTimes(kseg1, t);
    timesOf(UNCACHED, 1, 0x1f801120, t);
    checkTimes(oneMore, t);
    timesOf(UNCACHED, 1, 0xbf801120, t);
    checkTimes(oneMore, t);
)

// The order as the CD-ROM ports show it. The last store sets DEV5 Delay/Size bit
// 13, which decides if a word load from 1F801800h reads that port four times or
// steps through all four. Uncached code still sees the old setting with four or
// five stores in front, and no longer when it is one opcode longer.
CESTER_MAYBE_TEST(order_of_a_load_in_the_routine, fetch_store_order,
    R8(0xbf801800) = 0;
    uint32_t mask = R8(0xbf801803) & 0xe0;
    cester_assert_uint_eq(0xe0, mask);
    for (unsigned dev = 0; dev < 2; dev++) {
        s_slow = dev ? DEV8_REG : SPU_REG;
        unsigned cached = oldSettingSeen(CACHED, 0);
        unsigned fill = oldSettingSeen(FILL, 0);
        unsigned uncached = oldSettingSeen(UNCACHED, 0);
        unsigned longer = oldSettingSeen(UNCACHED, 1);
        cester_assert_uint_eq(0x3c, cached);
        cester_assert_uint_eq(0x3e, fill);
        cester_assert_uint_eq(0x30, uncached);
        cester_assert_uint_eq(0, longer);
    }
)

// A routine of two opcodes in the BIOS ROM. After a call through KSEG1 nothing is
// left in the queue, after the same call through the i-cache it is.
CESTER_MAYBE_TEST(rom_routine, fetch_store_order,
    static const uint8_t cachedKuseg[6] = {13, 14, 39, 39, 39, 39};
    static const uint8_t cachedKseg1[6] = {13, 14, 39, 71, 103, 135};
    static const uint8_t uncached[6] = {63, 91, 118, 150, 150, 177};
    uint32_t t[6];
    s_slow = DEV8_REG;
    cester_assert_uint_ne(0, s_called[ROM_UNCACHED]);
    timesOf(ROM_CACHED, 0, 0x1f801120, t);
    checkTimes(cachedKuseg, t);
    timesOf(ROM_CACHED, 0, 0xbf801120, t);
    checkTimes(cachedKseg1, t);
    timesOf(ROM_UNCACHED, 0, 0x1f801120, t);
    checkTimes(uncached, t);
    timesOf(ROM_UNCACHED, 0, 0xbf801120, t);
    checkTimes(uncached, t);
    unsigned cached = oldSettingSeen(ROM_CACHED, 0);
    unsigned through = oldSettingSeen(ROM_UNCACHED, 0);
    cester_assert_uint_eq(0x3c, cached);
    cester_assert_uint_eq(0, through);
)

CESTER_TEST(rom_routine_is_found, fetch_store_order,
    cester_assert_uint_ne(0, s_called[ROM_UNCACHED]);
    cester_assert_uint_eq(JR_RA, R32(s_called[ROM_UNCACHED]));
)
