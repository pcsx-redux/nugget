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

/* Code that has run stays in the i-cache when something overwrites it in RAM.
 *
 * The i-cache sees neither stores nor DMAs. The old code runs until other code
 * takes its lines, or until a flush. Formula One 2000 (Europe) and Formula One
 * Arcade (Europe) call a three instruction stub once, unpack the program over
 * it, and then jump to the stub.
 *
 * tests/cpu/icache looks at the tags and words of the cache. This one only runs
 * code, and never isolates the cache between two calls: a recompiler may drop
 * all it has compiled there. Each sequence runs from KSEG1, so the routines
 * under test are the only cached code.
 */

#include "common/hardware/dma.h"
#include "common/hardware/hwregs.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
    void flushCache(void);
    typedef uint32_t Routine(void);

    enum { WORDS = 12 };
    /* The second half shares its lines with the first one. */
    static uint32_t s_code[2048] __attribute__((aligned(4096)));
    static uint32_t s_returned[4];
    static int s_interruptsWereEnabled;

#define UNCACHED(f) ((__typeof__(&(f)))((uint32_t)&(f) | 0x20000000))
#define UNCACHED_CODE ((volatile uint32_t *)((uint32_t)s_code | 0x20000000))

    /* Adds value to $v0 in every word but two, and returns the sum. */
    static __attribute__((always_inline)) inline void routine(volatile uint32_t *at, unsigned words, uint32_t value) {
        at[0] = 0x24020000 | value;                                           // addiu $v0, $zero, value
        for (unsigned i = 1; i < words - 2; i++) at[i] = 0x24420000 | value;  // addiu $v0, $v0, value
        at[words - 2] = 0x03e00008;                                           // jr    $ra
        at[words - 1] = 0;
    }

    static __attribute__((noinline)) void storeSequence(volatile uint32_t *at, unsigned words) {
        Routine *run = (Routine *)((uint32_t)at & ~0x20000000);
        Routine *other = (Routine *)(s_code + 1024);
        asm("" : "+r"(other));  // a direct call from here would stay in KSEG1
        routine(at, words, 1);
        routine(UNCACHED_CODE + 1024, WORDS, 0);
        flushCache();
        s_returned[0] = run();
        routine(at, words, 2);
        s_returned[1] = run();
        other();
        s_returned[2] = run();
        routine(at, words, 3);
        flushCache();
        s_returned[3] = run();
        flushCache();
    }

    static __attribute__((noinline)) void dmaSequence(volatile uint32_t *at, unsigned words) {
        Routine *run = (Routine *)((uint32_t)at & ~0x20000000);
        routine(at, words, 1);
        flushCache();
        s_returned[0] = run();
        DPCR |= 0x08000000;
        DMA_CTRL[DMA_GPUOTC].MADR = (uint32_t)(at + words - 1) & 0x1fffff;
        DMA_CTRL[DMA_GPUOTC].BCR = words;
        DMA_CTRL[DMA_GPUOTC].CHCR = 0x11000002;
        while (DMA_CTRL[DMA_GPUOTC].CHCR & 0x01000000);
        s_returned[2] = at[0];
        s_returned[1] = run();
        flushCache();
    }

    /* A fetch fills its line from the word it wants on, so the first two words of this line are not in the cache
       yet, and the run from there on fetches the whole line again. */
    static __attribute__((noinline)) void lineSequence(volatile uint32_t *at) {
        Routine *whole = (Routine *)((uint32_t)at & ~0x20000000);
        Routine *end = (Routine *)((uint32_t)(at + 2) & ~0x20000000);
        at[0] = 0;
        at[1] = 0;
        routine(at + 2, 3, 1);
        flushCache();
        s_returned[0] = end();
        routine(at + 2, 3, 2);
        s_returned[1] = end();
        s_returned[2] = whole();
        s_returned[3] = end();
        flushCache();
    }

    /* The line comes back from its third word on, as when a loop goes on after an interrupt handler took its line.
       A run from the first word on then fetches all of it. */
    static __attribute__((noinline)) void halfLineSequence(volatile uint32_t *at) {
        Routine *whole = (Routine *)((uint32_t)at & ~0x20000000);
        Routine *end = (Routine *)((uint32_t)(at + 2) & ~0x20000000);
        Routine *other = (Routine *)(s_code + 1024);
        asm("" : "+r"(other));
        at[0] = 0;
        at[1] = 0;
        routine(at + 2, 3, 1);
        routine(UNCACHED_CODE + 1024, WORDS, 0);
        flushCache();
        s_returned[0] = whole();
        other();
        s_returned[1] = end();
        at[0] = 0;  // a store to the first word too, for a recompiler
        routine(at + 2, 3, 2);
        s_returned[2] = end();
        s_returned[3] = whole();
        flushCache();
    }

    /* The last of three lines is taken and fetched again from RAM. The first two are still the old ones on a
       console, but the last line starts the sum again, so the result only shows that it is the new one. */
    static __attribute__((noinline)) void oneNewLineSequence(volatile uint32_t *at) {
        Routine *run = (Routine *)((uint32_t)at & ~0x20000000);
        Routine *last = (Routine *)((uint32_t)(at + 8) & ~0x20000000);
        Routine *other = (Routine *)(s_code + 1024 + 8);
        asm("" : "+r"(other));
        routine(at, WORDS, 1);
        routine(UNCACHED_CODE + 1024 + 8, 4, 0);
        flushCache();
        s_returned[0] = run();
        routine(at, WORDS, 2);
        at[8] = 0x24020000;  // addiu $v0, $zero, 0
        s_returned[1] = run();
        other();
        s_returned[2] = last();
        s_returned[3] = run();
        flushCache();
    }

    /* Other code takes the line, and the first half of it, which has run before, fetches all of it again. The store
       after that changes nothing in the cache. */
    static __attribute__((noinline)) void twoHalvesSequence(volatile uint32_t *at, int storeAtTheEnd) {
        Routine *start = (Routine *)((uint32_t)at & ~0x20000000);
        Routine *end = (Routine *)((uint32_t)(at + 2) & ~0x20000000);
        Routine *other = (Routine *)(s_code + 1024);
        asm("" : "+r"(other));
        for (unsigned i = 0; i < 4; i += 2) {
            at[i] = 0x03e00008;      // jr    $ra
            at[i + 1] = 0x24020001;  // addiu $v0, $zero, 1
        }
        routine(UNCACHED_CODE + 1024, WORDS, 0);
        flushCache();
        start();
        s_returned[0] = end();
        at[2] = 0x03e00008;
        at[3] = 0x24020002;
        s_returned[1] = end();
        start();
        s_returned[2] = end();
        other();
        start();
        if (storeAtTheEnd) at[0] = 0x03e00008;
        s_returned[3] = end();
        flushCache();
    }

    /* A compiler knows the address of each store here, and no flush comes after the second four. F1 2000 (Europe)
       writes its own exception vector that way. */
    static __attribute__((noinline)) void storeToFixedAddresses(void) { routine(UNCACHED_CODE, 4, 2); }
    static __attribute__((noinline)) void fixedAddressSequence(void) {
        Routine *run = (Routine *)s_code;
        Routine *other = (Routine *)(s_code + 1024);
        asm("" : "+r"(run), "+r"(other));
        routine(UNCACHED_CODE, 4, 1);
        routine(UNCACHED_CODE + 1024, WORDS, 0);
        flushCache();
        s_returned[0] = run();
        storeToFixedAddresses();
        s_returned[1] = run();
        other();
        s_returned[2] = run();
        flushCache();
    }

    static __attribute__((noinline)) void neverRunSequence(volatile uint32_t *at, unsigned words) {
        routine(at, words, 1);
        flushCache();
        routine(at, words, 2);
        s_returned[0] = ((Routine *)((uint32_t)at & ~0x20000000))();
        flushCache();
    }
)

CESTER_BEFORE_ALL(overwritten_code_tests,
    s_interruptsWereEnabled = enterCriticalSection();
)

CESTER_AFTER_ALL(overwritten_code_tests,
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(storesOverOneLine, overwritten_code_tests,
    UNCACHED(storeSequence)(UNCACHED_CODE, 4);
    cester_assert_uint_eq(2, s_returned[0]);
    cester_assert_uint_eq(2, s_returned[1]);
    cester_assert_uint_eq(4, s_returned[2]);
    cester_assert_uint_eq(6, s_returned[3]);
)

CESTER_TEST(storesOverThreeLines, overwritten_code_tests,
    UNCACHED(storeSequence)(UNCACHED_CODE, WORDS);
    cester_assert_uint_eq(10, s_returned[0]);
    cester_assert_uint_eq(10, s_returned[1]);
    cester_assert_uint_eq(20, s_returned[2]);
    cester_assert_uint_eq(30, s_returned[3]);
)

CESTER_TEST(storesThroughKSEG0, overwritten_code_tests,
    UNCACHED(storeSequence)(s_code, 4);
    cester_assert_uint_eq(2, s_returned[0]);
    cester_assert_uint_eq(2, s_returned[1]);
    cester_assert_uint_eq(4, s_returned[2]);
    cester_assert_uint_eq(6, s_returned[3]);
)

CESTER_TEST(storesToFixedAddresses, overwritten_code_tests,
    UNCACHED(fixedAddressSequence)();
    cester_assert_uint_eq(2, s_returned[0]);
    cester_assert_uint_eq(2, s_returned[1]);
    cester_assert_uint_eq(4, s_returned[2]);
)

CESTER_TEST(dmaOverCode, overwritten_code_tests,
    UNCACHED(dmaSequence)(UNCACHED_CODE, 4);
    cester_assert_uint_eq(2, s_returned[0]);
    cester_assert_uint_eq(2, s_returned[1]);
    cester_assert_uint_eq(0x00ffffff, s_returned[2]);
)

CESTER_TEST(lineFetchedAgain, overwritten_code_tests,
    UNCACHED(lineSequence)(UNCACHED_CODE);
    cester_assert_uint_eq(1, s_returned[0]);
    cester_assert_uint_eq(1, s_returned[1]);
    cester_assert_uint_eq(2, s_returned[2]);
    cester_assert_uint_eq(2, s_returned[3]);
)

CESTER_TEST(halfLineFetchedAgain, overwritten_code_tests,
    UNCACHED(halfLineSequence)(UNCACHED_CODE);
    cester_assert_uint_eq(1, s_returned[0]);
    cester_assert_uint_eq(1, s_returned[1]);
    cester_assert_uint_eq(1, s_returned[2]);
    cester_assert_uint_eq(2, s_returned[3]);
)

CESTER_TEST(oneNewLine, overwritten_code_tests,
    UNCACHED(oneNewLineSequence)(UNCACHED_CODE);
    cester_assert_uint_eq(10, s_returned[0]);
    cester_assert_uint_eq(10, s_returned[1]);
    cester_assert_uint_eq(2, s_returned[2]);
    cester_assert_uint_eq(2, s_returned[3]);
)

CESTER_TEST(lineFetchedByItsOtherHalf, overwritten_code_tests,
    UNCACHED(twoHalvesSequence)(UNCACHED_CODE, 0);
    cester_assert_uint_eq(1, s_returned[0]);
    cester_assert_uint_eq(1, s_returned[1]);
    cester_assert_uint_eq(1, s_returned[2]);
    cester_assert_uint_eq(2, s_returned[3]);
)

CESTER_TEST(lineFetchedThenOtherHalfStored, overwritten_code_tests,
    UNCACHED(twoHalvesSequence)(UNCACHED_CODE, 1);
    cester_assert_uint_eq(1, s_returned[0]);
    cester_assert_uint_eq(1, s_returned[1]);
    cester_assert_uint_eq(1, s_returned[2]);
    cester_assert_uint_eq(2, s_returned[3]);
)

CESTER_TEST(codeThatNeverRan, overwritten_code_tests,
    UNCACHED(neverRunSequence)(UNCACHED_CODE, 4);
    cester_assert_uint_eq(4, s_returned[0]);
)
