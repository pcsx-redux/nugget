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
#include "../exception-state/frag.h"
#include "exotic/cester.h"

// clang-format off

// Where the CPU can run code from. Each target is called once, with `jr $ra`
// and a nop there if something can be written to it. A fetch outside of every
// region's window raises an instruction bus error, with EPC at the target. The
// expansion regions are left out: what is read there depends on the console.
//
// A vblank interrupt ends the pass if the code at a target never comes back.

CESTER_BODY(
    static uint32_t s_ram[4] __attribute__((aligned(16)));
    static uint32_t s_ops[FRAG_WORDS];
    static unsigned s_bad;
    static volatile uint32_t * const s_istat = (volatile uint32_t *)0xbf801070;
    static volatile uint32_t * const s_imask = (volatile uint32_t *)0xbf801074;
    static volatile uint32_t * const s_bcr = (volatile uint32_t *)0xbf801084;
    static volatile uint16_t * const s_voice = (volatile uint16_t *)0xbf801c00;

    static void put(uint32_t address) {
        volatile uint32_t * p = (volatile uint32_t *)address;
        p[0] = OP_JR(RA);
        p[1] = OP_NOP;
    }

    // Calls the target. want: NONE if it runs, or an exception.
    static void call(uint32_t target, uint32_t want) {
        unsigned n = 0;
        fragInit();
        trapClear();
        s_ops[n++] = OP_MOVE(T9, RA);
        s_ops[n++] = OP_ADDIU(V0, 0, 0);
        s_ops[n++] = OP_JALR(RA, A0);
        s_ops[n++] = OP_NOP;
        s_ops[n++] = OP_ADDIU(V0, 0, 1);
        s_ops[n++] = OP_JR(T9);
        s_ops[n++] = OP_NOP;
        fragLoad(s_ops, n);
        s_trap.in[0] = target;
        uint32_t mask = *s_imask;
        *s_imask = 0;
        *s_istat = ~1;
        while (!(*s_istat & 1));
        *s_istat = ~1;
        *s_imask = 1;
        s_trap.sr |= 0x401;
        trapRun(ALIAS(s_code, KSEG1), 1);
        *s_imask = mask;
        uint32_t got = s_trap.count ? excCode() : s_trap.regs[V0] == 1 ? NONE : LOST;
        // CE keeps the value from the exception before
        if (!s_beforeBad && got == want && (want == NONE || (s_trap.epc == target && !(s_trap.cause >> 31) && s_trap.badv == BADV_BEFORE))) return;
        s_bad++;
        ramsyscall_printf("  %08x: expected %x, got %x, EPC %08x, Cause %08x, BadVaddr %08x\n", target, want, got, s_trap.epc, s_trap.cause, s_trap.badv);
    }
    static void callThrough(uint32_t physical, uint32_t want) {
        call(ALIAS(physical, KUSEG), want);
        call(ALIAS(physical, KSEG0), want);
        call(ALIAS(physical, KSEG1), want);
    }
)

CESTER_BEFORE_EACH(fetch_map, testname, testindex,
    s_bad = 0;
)

// RAM and its mirrors, in the 8MB window that bits 9-11 of RAM_SIZE = 5 select.
CESTER_TEST(ram, fetch_map,
    cester_assert_uint_eq(5, (*(volatile uint32_t *)0xbf801060 >> 9) & 7);
    put(ALIAS(s_ram, KSEG1));
    for (unsigned mirror = 0; mirror < 8; mirror += 2) callThrough((uint32_t)s_ram + mirror * 0x100000, NONE);
    cester_assert_uint_eq(0, s_bad);
)

// DMA and SPU registers can hold code.
CESTER_MAYBE_TEST(registers, fetch_map,
    uint32_t bcr = s_bcr[0];
    uint32_t chcr = s_bcr[1];
    put((uint32_t)s_bcr);
    callThrough((uint32_t)s_bcr, NONE);
    s_bcr[0] = bcr;
    s_bcr[1] = chcr;
    uint16_t old[4];
    for (unsigned i = 0; i < 4; i++) old[i] = s_voice[i];
    s_voice[0] = OP_JR(RA) & 0xffff;
    s_voice[1] = OP_JR(RA) >> 16;
    s_voice[2] = s_voice[3] = 0;
    callThrough((uint32_t)s_voice, NONE);
    for (unsigned i = 0; i < 4; i++) s_voice[i] = old[i];
    cester_assert_uint_eq(0, s_bad);
)

// Loads from the scratchpad work through KUSEG and KSEG0. Fetches don't.
CESTER_MAYBE_TEST(scratchpad, fetch_map,
    put(0x1f800000);
    put(0x1f8003f8);
    cester_assert_uint_eq(OP_JR(RA), *(volatile uint32_t *)0x1f800000);
    cester_assert_uint_eq(OP_JR(RA), *(volatile uint32_t *)0x9f8003f8);
    callThrough(0x1f800000, IBE);
    callThrough(0x1f8003f8, IBE);
    cester_assert_uint_eq(0, s_bad);
)

// RAM past the window, and addresses that are nothing's.
CESTER_MAYBE_TEST(nothing_there, fetch_map,
    static const uint32_t physical[] = {0x00800000, 0x00a00000, 0x10000000, 0x1f7ffff8, 0x1f800400, 0x1f804000, 0x1f900000, 0x1fb00000,
        0x1fc80000, 0x1fe00000};
    static const uint32_t others[] = {0x20000000, 0x40000000, 0x60000000, 0x7ffffff0, 0xc0000000, 0xe0000000};
    for (unsigned i = 0; i < sizeof(physical) / sizeof(physical[0]); i++) callThrough(physical[i], IBE);
    for (unsigned i = 0; i < sizeof(others) / sizeof(others[0]); i++) call(others[i], IBE);
    cester_assert_uint_eq(0, s_bad);
)
