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

/* Code that overwrites one of its own instructions further down, then runs
 * into it.
 *
 * The routine is a store followed by twelve instructions, and the store
 * replaces the nth of these. s_ran[n] tells which one ran: 1 is the old
 * instruction, 2 the new one.
 *
 * Measured on SCPH-1000, 1001, 5501, 7001 and 9002, all the same:
 * - Uncached code (KSEG1) runs the old instruction right after the store, and
 *   the new one from the third on. The second goes either way, depending on
 *   how many stores come before that one.
 * - Cached code whose line is being filled runs the old one in the line of the
 *   store, and the new one in the lines after it.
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

CESTER_BODY(
    enum { LENGTH = 12 };
    typedef uint32_t Routine(volatile uint32_t *where, uint32_t value, volatile uint32_t *other);
    void flushCache(void);

    static int s_interruptsWereEnabled;
    static uint32_t s_code[64] __attribute__((aligned(256)));
    static uint32_t s_other[4];
    static uint32_t s_ran[LENGTH + 1];

#define SEGMENT(p, segment) ((__typeof__(&(p)[0]))(((uint32_t)(p) & 0x1fffffff) | (segment)))

    /* queued: how many stores go before the one to the code. */
    static void sweep(const char *name, uint32_t codeSegment, uint32_t storeSegment, unsigned queued) {
        volatile uint32_t *code = SEGMENT(s_code, 0xa0000000);
        for (unsigned n = 1; n <= LENGTH; n++) {
            unsigned at = 0;
            code[at++] = 0x24020000;  /* addiu $v0, $zero, 0 */
            while (at < 4 - queued) code[at++] = 0;  /* the store to the code is the fifth word */
            for (unsigned i = 0; i < queued; i++) code[at++] = 0xacc50000 | (i * 4);  /* sw $a1, i * 4($a2) */
            code[at++] = 0xac850000;                                                  /* sw $a1, 0($a0) */
            volatile uint32_t *where = &code[at + n - 1];
            for (unsigned i = 1; i <= LENGTH; i++) code[at++] = 0;
            *where = 0x24020001;      /* addiu $v0, $zero, 1 */
            code[at++] = 0x03e00008;  /* jr $ra */
            code[at++] = 0;
            flushCache();
            Routine *routine = (Routine *)SEGMENT(s_code, codeSegment);
            s_ran[n] = routine(SEGMENT(where, storeSegment), 0x24020002, s_other);
        }
        ramsyscall_printf("T %s:", name);
        for (unsigned n = 1; n <= LENGTH; n++) ramsyscall_printf(" %d", s_ran[n]);
        ramsyscall_printf("\n");
    }
)

CESTER_BEFORE_ALL(store_ahead_tests,
    s_interruptsWereEnabled = enterCriticalSection();
)

CESTER_AFTER_ALL(store_ahead_tests,
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_BODY(
    static void uncachedSweep(unsigned i) {
        static const uint32_t segments[3] = {0xa0000000, 0x80000000, 0x00000000};
        if (i < 3) {
            sweep("uncached code", 0xa0000000, segments[i], 0);
        } else {
            sweep("uncached code, stores queued", 0xa0000000, 0x80000000, i - 2);
        }
    }
)

CESTER_TEST(uncachedCodeSeesItsStore, store_ahead_tests,
    for (unsigned i = 0; i < 6; i++) {
        uncachedSweep(i);
        for (unsigned n = 3; n <= LENGTH; n++) cester_assert_uint_eq(2, s_ran[n]);
    }
)

CESTER_MAYBE_TEST(uncachedCodeMissesItNextToTheStore, store_ahead_tests,
    for (unsigned i = 0; i < 6; i++) {
        uncachedSweep(i);
        cester_assert_uint_eq(1, s_ran[1]);
    }
)

/* The store is the first word of an i-cache line. */
CESTER_TEST(cachedCodeMissesItInTheSameLine, store_ahead_tests,
    for (unsigned queued = 0; queued <= 3; queued++) {
        sweep("cold code", 0x80000000, 0x80000000, queued);
        for (unsigned n = 1; n <= LENGTH; n++) cester_assert_uint_eq(n < 4 ? 1 : 2, s_ran[n]);
    }
)
