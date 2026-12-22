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

/* The data address break (BDA), alone and together with the program counter
 * break (BPC).
 *
 * DCIC bit 29 (KD) arms the breaks for KSEG0 and KSEG1 addresses, bit 30 (UD)
 * for KUSEG addresses. For a data break that is the address of the load or
 * store, for a program counter break the address of the opcode. The mode the
 * CPU is in makes no difference.
 *
 * Each case runs one load or store in a small piece of code, called through
 * the segment to test. The masks ignore the segment bits, so that only KD and
 * UD can tell the segments apart.
 */

CESTER_BODY(
    void installExceptionHandlers(uint32_t (*handler)(uint32_t * regs, uint32_t from));
    void uninstallExceptionHandlers();

    static uint32_t s_code[64] __attribute__((aligned(256)));
    static volatile uint32_t s_data[64] __attribute__((aligned(256)));

    struct Hit {
        uint32_t from;
        uint32_t code; // ExcCode
        uint32_t epc;
        uint32_t dcic;
    };
    static struct Hit s_hits[4];
    static unsigned s_count;

    // Set: a data break is the only one turned off, even if DCIC reports both.
    static int s_keepPcBreak;

    static uint32_t handler(uint32_t * regs, uint32_t from) {
        uint32_t dcic;
        uint32_t epc;
        uint32_t cause;
        uint32_t sr;
        __asm__ volatile("mfc0 %0, $7\nnop\nmtc0 $0, $7\nmfc0 %1, $14\nnop\nmfc0 %2, $13\nnop\nmfc0 %3, $12\nnop"
                         : "=&r"(dcic), "=&r"(epc), "=&r"(cause), "=&r"(sr));
        uint32_t code = (cause >> 2) & 31;
        if (code == 8) { // the syscall that ends the user mode part: stay in kernel mode
            __asm__ volatile("mtc0 %0, $12\nnop" : : "r"(sr & ~8));
            return epc + 4;
        }
        if (s_count < 4) {
            s_hits[s_count].from = from;
            s_hits[s_count].code = code;
            s_hits[s_count].epc = epc;
            s_hits[s_count].dcic = dcic;
        }
        s_count++;
        if (from != 0x40) return epc + 4;
        // Turn off the break that has hit, leave the other one on, and run the opcode again.
        uint32_t next = dcic & 0xff800000;
        if ((dcic & 2) && !(s_keepPcBreak && (dcic & 4))) next &= ~0x01000000;
        if (dcic & 4) next &= ~0x02000000;
        if (!(dcic & 6) || s_count > 3) next = 0;
        __asm__ volatile("mtc0 %0, $7\nnop\nnop" : : "r"(next));
        return epc;
    }

#define OP_INDEX 10
#define LW 0x8c820000 // lw v0, 0(a0)
#define SW 0xac850000 // sw a1, 0(a0)
#define NOP 0
#define DE 0x00800000
#define PCE 0x01000000
#define DATA 0x0e000000 // DAE, DR and DW
#define KD 0x20000000
#define UD 0x40000000
#define TR 0x80000000

    static const uint32_t s_segments[3] = {0x00000000, 0x80000000, 0xa0000000};

    // Runs one opcode with both breakpoints set. bpcIndex is the opcode the
    // program counter break is on. Returns DCIC as it was at the end.
    static uint32_t s_final;
    static void go(uint32_t opcode, uint32_t codeSegment, uint32_t dataSegment, unsigned bpcIndex, uint32_t dcic, int user) {
        uint32_t sr;
        for (unsigned i = 0; i < 40; i++) s_code[i] = NOP;
        s_code[0] = 0x40853800;                          // mtc0 a1, dcic
        if (user) s_code[3] = 0x40866000;                // mtc0 a2, sr
        s_code[OP_INDEX] = opcode;
        if (user) s_code[24] = 0x0000000c;               // syscall
        s_code[26] = 0x40033800;                         // mfc0 v1, dcic
        s_code[28] = 0x40803800;                         // mtc0 zero, dcic
        s_code[31] = 0x03e00008;                         // jr ra
        syscall_flushCache();
        uint32_t code = (uint32_t)s_code & 0x1fffffff;
        uint32_t data = (uint32_t)s_data & 0x1fffffff;
        __asm__ volatile("mtc0 $0, $7\nnop\nmtc0 %0, $3\nmtc0 %1, $5\nmtc0 %2, $9\nmtc0 %2, $11\nnop"
                         : : "r"(code + bpcIndex * 4), "r"(data), "r"(0x1fffffff));
        __asm__ volatile("mfc0 %0, $12\nnop" : "=r"(sr));
        s_count = 0;
        for (unsigned i = 0; i < 4; i++) s_hits[i].from = s_hits[i].code = s_hits[i].epc = s_hits[i].dcic = 0;
        uint64_t (*fn)(uint32_t, uint32_t, uint32_t) = (uint64_t(*)(uint32_t, uint32_t, uint32_t))(code | codeSegment);
        s_final = fn(data | dataSegment, dcic, sr | 2) >> 32;
    }
    static uint32_t opAddress(uint32_t segment) { return (((uint32_t)s_code & 0x1fffffff) | segment) + OP_INDEX * 4; }

    static int s_interruptsWereEnabled;
    static uint32_t s_oldIMASK;
)

CESTER_BEFORE_ALL(data_break,
    s_interruptsWereEnabled = enterCriticalSection();
    s_oldIMASK = *(volatile uint32_t *)0xbf801074;
    *(volatile uint32_t *)0xbf801074 = 0;
    installExceptionHandlers(handler);
    syscall_flushCache();
)

CESTER_AFTER_ALL(data_break,
    uninstallExceptionHandlers();
    syscall_flushCache();
    *(volatile uint32_t *)0xbf801074 = s_oldIMASK;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(data_break_goes_by_the_segment_of_the_data, data_break,
    for (unsigned c = 0; c < 3; c++) for (unsigned d = 0; d < 3; d++) for (unsigned store = 0; store < 2; store++) for (unsigned k = 0; k < 4; k++) {
        go(store ? SW : LW, s_segments[c], s_segments[d], 63, TR | DE | DATA | (k * KD), 0);
        unsigned expected = d ? k & 1 : k >> 1;
        cester_assert_uint_eq(expected, s_count);
        if (!expected) continue;
        cester_assert_uint_eq(0x40, s_hits[0].from);
        cester_assert_uint_eq(9, s_hits[0].code);
        cester_assert_uint_eq(opAddress(s_segments[c]), s_hits[0].epc);
    }
)

// In user mode a KUSEG address still needs UD. KSEG0 and KSEG1 give an address
// error there, which also shows that the CPU is in user mode, and no break.
CESTER_MAYBE_TEST(data_break_in_user_mode, data_break,
    for (unsigned d = 0; d < 3; d++) for (unsigned store = 0; store < 2; store++) for (unsigned k = 0; k < 4; k++) {
        go(store ? SW : LW, 0, s_segments[d], 63, TR | DE | DATA | (k * KD), 1);
        unsigned expected = d ? 1 : k >> 1;
        cester_assert_uint_eq(expected, s_count);
        if (!expected) continue;
        cester_assert_uint_eq(d ? 0x80 : 0x40, s_hits[0].from);
        cester_assert_uint_eq(d ? 4 + store : 9, s_hits[0].code);
        cester_assert_uint_eq(opAddress(0), s_hits[0].epc);
    }
)

CESTER_TEST(pc_break_goes_by_the_segment_of_the_code, data_break,
    for (unsigned c = 0; c < 4; c++) for (unsigned k = 0; k < 4; k++) {
        int user = c == 3;
        uint32_t segment = user ? 0 : s_segments[c];
        go(NOP, segment, 0, OP_INDEX, TR | DE | PCE | (k * KD), user);
        unsigned expected = segment ? k & 1 : k >> 1;
        cester_assert_uint_eq(expected, s_count);
        if (!expected) continue;
        cester_assert_uint_eq(0x40, s_hits[0].from);
        cester_assert_uint_eq(opAddress(segment), s_hits[0].epc);
    }
)

CESTER_MAYBE_TEST(one_break_sets_its_own_status_bits, data_break,
    go(LW, 0x80000000, 0x80000000, 63, TR | UD | KD | DE | DATA, 0);
    cester_assert_uint_eq(1, s_count);
    cester_assert_uint_eq(0x0d, s_hits[0].dcic & 0x3f);
    go(SW, 0x80000000, 0x80000000, 63, TR | UD | KD | DE | DATA, 0);
    cester_assert_uint_eq(1, s_count);
    cester_assert_uint_eq(0x15, s_hits[0].dcic & 0x3f);
    go(LW, 0x80000000, 0x80000000, OP_INDEX, TR | UD | KD | DE | PCE, 0);
    cester_assert_uint_eq(1, s_count);
    cester_assert_uint_eq(0x03, s_hits[0].dcic & 0x3f);
)

// Both breaks on the same load or store: the program counter break comes first,
// before the opcode has run. The data break comes when it is run again.
CESTER_MAYBE_TEST(both_breaks_on_one_opcode, data_break,
    for (unsigned c = 1; c < 3; c++) for (unsigned store = 0; store < 2; store++) {
        go(store ? SW : LW, s_segments[c], 0x80000000, OP_INDEX, TR | UD | KD | DE | PCE | DATA, 0);
        cester_assert_uint_eq(2, s_count);
        cester_assert_uint_eq(0x03, s_hits[0].dcic & 0x3f);
        cester_assert_uint_eq(opAddress(s_segments[c]), s_hits[0].epc);
        cester_assert_uint_eq(store ? 0x15 : 0x0d, s_hits[1].dcic & 0x3f);
        cester_assert_uint_eq(opAddress(s_segments[c]), s_hits[1].epc);
    }
)

// The program counter break on a later opcode. Up to three opcodes after the load
// or store DCIC already reports it with the data break, in a single exception,
// although the CPU has not run that far. From the fourth on it comes on its own.
CESTER_MAYBE_TEST(pc_break_shortly_after_a_data_break, data_break,
    for (unsigned c = 1; c < 3; c++) for (unsigned store = 0; store < 2; store++) for (unsigned distance = 1; distance < 7; distance++) {
        go(store ? SW : LW, s_segments[c], 0x80000000, OP_INDEX + distance, TR | UD | KD | DE | PCE | DATA, 0);
        uint32_t data = store ? 0x15 : 0x0d;
        cester_assert_uint_eq(distance < 4 ? 1 : 2, s_count);
        cester_assert_uint_eq(distance < 4 ? data | 2 : data, s_hits[0].dcic & 0x3f);
        cester_assert_uint_eq(opAddress(s_segments[c]), s_hits[0].epc);
        if (distance < 4) continue;
        cester_assert_uint_eq(0x03, s_hits[1].dcic & 0x3f);
        cester_assert_uint_eq(opAddress(s_segments[c]) + distance * 4, s_hits[1].epc);
    }
)

// The same with a handler that turns off only the data break. The program counter
// break then hits at its own address, once the CPU gets there.
CESTER_MAYBE_TEST(pc_break_left_on_after_a_data_break, data_break,
    s_keepPcBreak = 1;
    for (unsigned c = 0; c < 3; c++) for (unsigned store = 0; store < 2; store++) for (unsigned distance = 1; distance < 7; distance++) {
        go(store ? SW : LW, s_segments[c], 0x80000000, OP_INDEX + distance, TR | UD | KD | DE | PCE | DATA, 0);
        ramsyscall_printf("KEEP code %08x %s +%d: n=%d [%08x +%d] [%08x +%d]\n", s_segments[c], store ? "sw" : "lw", distance, s_count,
            s_hits[0].dcic, s_hits[0].epc - opAddress(s_segments[c]), s_hits[1].dcic, s_hits[1].epc - opAddress(s_segments[c]));
        uint32_t data = store ? 0x15 : 0x0d;
        cester_assert_uint_eq(2, s_count);
        cester_assert_uint_eq(distance < 4 ? data | 2 : data, s_hits[0].dcic & 0x3f);
        cester_assert_uint_eq(opAddress(s_segments[c]), s_hits[0].epc);
        cester_assert_uint_eq(0x40, s_hits[1].from);
        cester_assert_uint_eq(0x03, s_hits[1].dcic & 0x3f);
        cester_assert_uint_eq(opAddress(s_segments[c]) + distance * 4, s_hits[1].epc);
    }
    s_keepPcBreak = 0;
)

// With TR clear there is no exception, and the status bits of both add up.
CESTER_MAYBE_TEST(both_breaks_without_trap, data_break,
    for (unsigned c = 1; c < 3; c++) for (unsigned store = 0; store < 2; store++) for (unsigned far = 0; far < 2; far++) {
        go(store ? SW : LW, s_segments[c], 0x80000000, far ? 63 : OP_INDEX + 1, UD | KD | DE | PCE | DATA, 0);
        cester_assert_uint_eq(0, s_count);
        cester_assert_uint_eq((store ? 0x15 : 0x0d) | (far ? 0 : 2), s_final & 0x3f);
    }
)
