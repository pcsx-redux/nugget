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

/* Loads and stores at constant addresses with COP0 SR.IsC set.
 *
 * isc.s has one routine per access. The address is built with a lui right
 * before the access, so a recompiler sees a constant one.
 *
 * With IsC set under the running BIU_CONFIG, 1E988h, an access goes to the
 * i-cache: a store leaves memory and I/O registers alone, and a load returns
 * the i-cache word (tests/cpu/bcc-store, spad-isc and isc-bus have the
 * measurements). Each routine runs isolated, normal, isolated and normal
 * again, since a recompiler may keep what it compiled in either state.
 */

#include "common/hardware/hwregs.h"
#include "common/hardware/irq.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
    typedef uint32_t Access(uint32_t sr, uint32_t value, volatile uint32_t *where);
    extern volatile uint32_t isc_word;
    extern Access isc_sw;
    extern Access isc_sh;
    extern Access isc_sb;
    extern Access isc_lw;
    extern Access isc_sh_istat;
    extern Access isc_sh_spu;
    void flushCache(void);

    static int s_interruptsWereEnabled;
    static uint32_t s_returned[4];
    static uint32_t s_memory[4];

#define UNCACHED(f) ((__typeof__(&(f)))((uint32_t)&(f) | 0x20000000))

    /* Runs from KSEG1, up to and including the flush: an isolated store
       overwrites an i-cache word and leaves its line valid, so cached code
       may not run before that. A flush between two accesses would also make
       a recompiler drop what it compiled. */
    static __attribute__((noinline)) void sequence(Access *access, const uint32_t *values, volatile uint32_t *where) {
        for (unsigned i = 0; i < 4; i++) {
            s_returned[i] = access((i & 1) ? 0 : 0x00010000, values[i], where);
            s_memory[i] = *where;
        }
        flushCache();
    }
)

CESTER_BEFORE_ALL(isc_const_tests,
    s_interruptsWereEnabled = enterCriticalSection();
    syscall_flushCache();
)

CESTER_AFTER_ALL(isc_const_tests,
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(isolatedSw, isc_const_tests,
    static const uint32_t values[4] = {0xaaaaaaa0, 0xbbbbbbb0, 0xccccccc0, 0xddddddd0};
    isc_word = 0x11223344;
    UNCACHED(sequence)(UNCACHED(isc_sw), values, &isc_word);
    cester_assert_uint_eq(0x11223344, s_memory[0]);
    cester_assert_uint_eq(0xbbbbbbb0, s_memory[1]);
    cester_assert_uint_eq(0xbbbbbbb0, s_memory[2]);
    cester_assert_uint_eq(0xddddddd0, s_memory[3]);
)

CESTER_TEST(isolatedSh, isc_const_tests,
    static const uint32_t values[4] = {0xaaaa, 0xbbbb, 0xcccc, 0xdddd};
    isc_word = 0x11223344;
    UNCACHED(sequence)(UNCACHED(isc_sh), values, &isc_word);
    cester_assert_uint_eq(0x11223344, s_memory[0]);
    cester_assert_uint_eq(0x1122bbbb, s_memory[1]);
    cester_assert_uint_eq(0x1122bbbb, s_memory[2]);
    cester_assert_uint_eq(0x1122dddd, s_memory[3]);
)

CESTER_TEST(isolatedSb, isc_const_tests,
    static const uint32_t values[4] = {0xaa, 0xbb, 0xcc, 0xdd};
    isc_word = 0x11223344;
    UNCACHED(sequence)(UNCACHED(isc_sb), values, &isc_word);
    cester_assert_uint_eq(0x11223344, s_memory[0]);
    cester_assert_uint_eq(0x112233bb, s_memory[1]);
    cester_assert_uint_eq(0x112233bb, s_memory[2]);
    cester_assert_uint_eq(0x112233dd, s_memory[3]);
)

/* isc_lw stores the value through a pointer first, which an isolated load at
   the same address then reads back. An SCPH-7001 or 9002 ANDs its low half
   with the scratchpad word at the same offset, hence the all ones there. */
CESTER_TEST(isolatedLw, isc_const_tests,
    static const uint32_t values[4] = {0xaaaaaaa0, 0xbbbbbbb0, 0xccccccc0, 0xddddddd0};
    volatile uint32_t *spad = (volatile uint32_t *)(0x1f800000 | ((uint32_t)&isc_word & 0x3fc));
    uint32_t saved = *spad;
    *spad = 0xffffffff;
    isc_word = 0x11223344;
    UNCACHED(sequence)(UNCACHED(isc_lw), values, &isc_word);
    *spad = saved;
    for (unsigned i = 0; i < 4; i++) cester_assert_uint_eq(values[i], s_returned[i]);
    cester_assert_uint_eq(0x11223344, s_memory[0]);
    cester_assert_uint_eq(0xbbbbbbb0, s_memory[2]);
)

/* A 0 bit written to I_STAT acknowledges that interrupt, unless the write is isolated. */
CESTER_TEST(isolatedShIStat, isc_const_tests,
    static const uint32_t values[4] = {0, 0xffff, 0, 0xffff & ~IRQ_VBLANK};
    while ((IREG & IRQ_VBLANK) == 0) asm("");
    UNCACHED(sequence)(UNCACHED(isc_sh_istat), values, &IREG);
    cester_assert_uint_eq(IRQ_VBLANK, s_memory[0] & IRQ_VBLANK);
    cester_assert_uint_eq(IRQ_VBLANK, s_memory[1] & IRQ_VBLANK);
    cester_assert_uint_eq(IRQ_VBLANK, s_memory[2] & IRQ_VBLANK);
    cester_assert_uint_eq(0, s_memory[3] & IRQ_VBLANK);
)

/* 1F801D84h is the reverb output volume, left. */
CESTER_TEST(isolatedShSpu, isc_const_tests,
    static const uint32_t values[4] = {0x0220, 0x0330, 0x0440, 0x0550};
    volatile uint16_t *volume = (volatile uint16_t *)0xbf801d84;
    uint16_t saved = *volume;
    *volume = 0x0110;
    UNCACHED(sequence)(UNCACHED(isc_sh_spu), values, (volatile uint32_t *)volume);
    *volume = saved;
    cester_assert_uint_eq(0x0110, s_memory[0] & 0xffff);
    cester_assert_uint_eq(0x0330, s_memory[1] & 0xffff);
    cester_assert_uint_eq(0x0330, s_memory[2] & 0xffff);
    cester_assert_uint_eq(0x0550, s_memory[3] & 0xffff);
)
