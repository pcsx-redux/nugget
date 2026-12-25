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

/* Instruction cache empirical tests.
 *
 * These tests probe the PS1's 4KB direct-mapped i-cache from real hardware.
 * All cache manipulation runs from KSEG1 (uncached) to avoid Heisenberg
 * effects.
 *
 * The i-cache has 256 lines of 4 words (16 bytes) each. Each line stores:
 *   - 4 code words (32 bits each)
 *   - A tag: physical_addr[31:12] | valid[3:0]
 *
 * Cache line index is determined by address bits [11:4].
 *
 * All tests run code out of s_testArea, an 8KiB buffer in this executable's
 * .bss aligned to 4KiB. TEST_BASE is s_testArea + 0x800 (KSEG0, line 128)
 * and TEST_ALT is TEST_BASE + 0x1000 (line 128 again, next physical page).
 * The buffer belongs to the test, so the code the tests write there never
 * touches kernel RAM (the BIOS relocates kernel code/data to 0x500 and up,
 * and both 0x800 and 0x1800 are kernel code in OpenBIOS and retail BIOS).
 * The uncached mirrors (| 0x20000000) are used for RAM writes that bypass
 * the i-cache.
 *
 * The tag probes take an address, not a line index: the isolated load or
 * store goes to that address' physical mirror, so the tag's match bit is
 * computed against, and tag writes set the address of, TEST_BASE's
 * physical page rather than page 0.
 */

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "common/hardware/hwregs.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

#define MIPS_JR_RA    0x03e00008
#define MIPS_NOP      0x00000000

/* Test address: s_testArea + 0x800, KSEG0, line 128 */
#define TEST_BASE     ((uint32_t)s_testArea + 0x800)
#define TEST_BASE_UNC (TEST_BASE | 0x20000000)
#define TEST_LINE     128    /* CACHE_LINE_INDEX(TEST_BASE), checked in fill_pattern */

/* Alternate address: same line, different physical page */
#define TEST_ALT      (TEST_BASE + 0x1000)
#define TEST_ALT_UNC  (TEST_ALT | 0x20000000)

#define CACHE_LINE_INDEX(addr) (((uint32_t)(addr) >> 4) & 0xff)

/* Word indexes of the DMA test routines in s_dmaArea, lines 60h and 70h */
#define DMA_OTC 384
#define DMA_GPU 448

/* TAG read decoding: valid bits and the match bit, the rest reads 0 (tests/cpu/bcc-store) */
#define TAG_VALID(x)  ((x) & 0x0f)
#define TAG_MATCH(x)  (((x) >> 4) & 1)

/* BIU_CONFIG (0xFFFE0130) values for controlling i-cache refill size.
   IBLKSZ is bits 8-9: 0 = 2-word refill, 1 = 4-word refill (default). */
#define BIU_NORMAL       0x0001e988  /* Default: RAM|DS|IBLKSZ_4|IS1|RDPRI|NOPAD|BGNT|LDSCH */
#define BIU_IBLKSZ_2WORD 0x0001e888  /* 2-word refill: clear IBLKSZ bit 8 */

CESTER_BODY(
    extern void icache_read_tag_line(uint32_t addr, uint32_t *out);
    extern void icache_read_code_line(unsigned line_index, uint32_t *out);
    extern void icache_flush_all_tags(void);
    extern void icache_write_tag(uint32_t addr, uint32_t value);
    extern void icache_write_code_word(unsigned word_index, uint32_t value);
    extern uint32_t icache_read_biu(void);
    extern void icache_fill_with_biu(uint32_t cached_addr, uint32_t biu_value);

    /* Code area for the tests: 8KiB, 4KiB aligned, so that TEST_BASE and
       TEST_ALT both land on line 128 in two different physical pages. */
    static uint32_t s_testArea[2048] __attribute__((aligned(4096)));

    static int s_interruptsWereEnabled;
    static uint32_t s_tagbuf[4];
    static uint32_t s_codebuf[4];

    /* Code area for the DMA tests, 64KiB aligned. The routines sit on
       i-cache lines 60h (DMA_OTC) and 70h (DMA_GPU), which the test
       bodies do not cover, so the code run between two calls cannot evict
       them. DMA_OTC's offset keeps bits 15..11 and 5..0 of the word's
       physical address clear: written by the OTC DMA, that address
       decodes as sll $zero, which does nothing. */
    static uint32_t s_dmaArea[512] __attribute__((aligned(65536)));

    /* Results of the *_seq helpers, read back by the tests. */
    static uint32_t s_results[10];

    /* Call a function through its KSEG1 alias. */
#define UNCACHED(f) ((__typeof__(&(f)))((uint32_t)&(f) | 0x20000000))

    /* The tests run everything from their first cache-affecting call to
       their last probe read from KSEG1, through these *_seq helpers, so
       that the cached test body, wherever the link puts it, cannot refill
       the line under test in between. A jal from KSEG1 stays in KSEG1, so
       the probes they call run uncached too. They only store results to
       out; the tests print and check them once the helper returns. */
    /* A KSEG0 routine to call from a helper. Hiding the address from the
       compiler keeps it from calling a constant address with a jal, which
       would stay in KSEG1 and run the routine uncached, without a fill. */
#define KSEG0_FN(addr) ({ uint32_t a_ = (uint32_t)(addr); __asm__("" : "+r"(a_)); (int (*)(void))a_; })

    static __attribute__((noinline)) void fill_pattern_seq(uint32_t *out) {
        volatile uint32_t *unc = (volatile uint32_t *)TEST_BASE_UNC;
        static const uint32_t biu_vals[] = { BIU_IBLKSZ_2WORD, BIU_NORMAL };
        for (int b = 0; b < 2; b++) {
            for (int word = 0; word < 4; word++) {
                unc[0] = MIPS_NOP;
                unc[1] = MIPS_NOP;
                unc[2] = MIPS_NOP;
                unc[3] = MIPS_NOP;
                unc[word] = MIPS_JR_RA;

                icache_flush_all_tags();
                icache_fill_with_biu((uint32_t)(TEST_BASE + word * 4), biu_vals[b]);
                icache_read_tag_line(TEST_BASE, s_tagbuf);
                out[b * 4 + word] = s_tagbuf[0];
            }
        }
    }

    static __attribute__((noinline)) void tag_is_physical_seq(uint32_t *out) {
        KSEG0_FN(TEST_BASE)();
        icache_read_tag_line(TEST_BASE, s_tagbuf);
        out[0] = s_tagbuf[0];
        icache_flush_all_tags();
        KSEG0_FN(TEST_ALT)();
        icache_read_tag_line(TEST_BASE, s_tagbuf);
        out[1] = s_tagbuf[0];
    }

    static __attribute__((noinline)) void valid_bits_seq(uint32_t *out) {
        static const uint32_t patterns[] = { 0x0, 0x1, 0x2, 0x4, 0x8, 0x5, 0xA, 0xF };
        for (int i = 0; i < 8; i++) {
            icache_write_tag(TEST_BASE, patterns[i]);
            icache_read_tag_line(TEST_BASE, s_tagbuf);
            out[i] = s_tagbuf[0];
        }
    }

    static __attribute__((noinline)) void code_survives_seq(uint32_t *out) {
        icache_write_code_word(TEST_LINE * 4 + 0, 0xAAAA0000);
        icache_write_code_word(TEST_LINE * 4 + 1, 0xBBBB1111);
        icache_write_code_word(TEST_LINE * 4 + 2, 0xCCCC2222);
        icache_write_code_word(TEST_LINE * 4 + 3, 0xDDDD3333);
        icache_write_tag(TEST_BASE, 0xF);
        icache_read_code_line(TEST_LINE, &out[0]);
        icache_write_tag(TEST_BASE, 0x0);
        icache_read_code_line(TEST_LINE, &out[4]);
    }

    static __attribute__((noinline)) void stale_cache_seq(uint32_t *out) {
        volatile uint32_t *unc = (volatile uint32_t *)TEST_BASE_UNC;
        int (*fn)(void) = KSEG0_FN(TEST_BASE);
        out[0] = fn();
        unc[0] = 0x24020002;  /* code B: addiu $v0, $zero, 2 (only in RAM) */
        out[1] = fn();  /* should still get 1 (stale) */
        icache_write_tag(TEST_BASE, 0xE);  /* invalidate word 0 only */
        out[2] = fn();  /* should get 2 (fresh from RAM) */
    }

    /* Fill words 0 and 1, put new code in RAM, enter at `word`. out: valid bits before and after, then the code words. */
    static __attribute__((noinline)) void late_entry_seq(uint32_t word, uint32_t *out) {
        volatile uint32_t *unc = (volatile uint32_t *)TEST_BASE_UNC;
        KSEG0_FN(TEST_BASE)();
        icache_write_tag(TEST_BASE, 0x3);
        for (int i = 0; i < 4; i++) unc[i] = i == (int)word ? MIPS_JR_RA : 0x34000000 | i;
        icache_read_tag_line(TEST_BASE, s_tagbuf);
        out[0] = s_tagbuf[0];
        KSEG0_FN(TEST_BASE + word * 4)();
        icache_read_tag_line(TEST_BASE, s_tagbuf);
        out[1] = s_tagbuf[0];
        icache_read_code_line(TEST_LINE, &out[2]);
    }

    /* Fill the line through `first`, change the code in RAM, run it through
       `second` and then through `first` again. */
    static __attribute__((noinline)) void alias_seq(uint32_t first, uint32_t second, uint32_t *out) {
        volatile uint32_t *unc = (volatile uint32_t *)TEST_BASE_UNC;
        out[0] = KSEG0_FN(first)();
        unc[0] = 0x24020002;  /* addiu $v0, $zero, 2 (only in RAM) */
        out[1] = KSEG0_FN(second)();
        icache_read_tag_line(second, s_tagbuf);
        out[2] = s_tagbuf[0];
        out[3] = KSEG0_FN(first)();
    }

    /* out: tag of the line before and after running a jr $ra in the ROM, then
       the code words, which hold another pattern before the run. */
    static __attribute__((noinline)) void rom_seq(uint32_t addr, uint32_t *out) {
        icache_flush_all_tags();
        for (int i = 0; i < 4; i++) icache_write_code_word(CACHE_LINE_INDEX(addr) * 4 + i, 0xdead0000 | i);
        icache_read_tag_line(addr, s_tagbuf);
        out[0] = s_tagbuf[0];
        KSEG0_FN(addr)();
        icache_read_tag_line(addr, s_tagbuf);
        out[1] = s_tagbuf[0];
        icache_read_code_line(CACHE_LINE_INDEX(addr), &out[2]);
    }

    /* Cycles for two calls in a row, the first behind an empty cache. */
    static __attribute__((noinline)) void rom_time_seq(uint32_t addr, uint32_t *out) {
        uint32_t mode = HW_U16(0xbf801124) & 0x3ff;
        HW_U16(0xbf801124) = 0;
        icache_flush_all_tags();
        for (int i = 0; i < 2; i++) {
            uint32_t start = HW_U16(0xbf801120);
            KSEG0_FN(addr)();
            out[i] = (HW_U16(0xbf801120) - start) & 0xffff;
        }
        HW_U16(0xbf801124) = mode;
    }

    static __attribute__((noinline)) void ram_writes_seq(uint32_t *out) {
        volatile uint32_t *unc = (volatile uint32_t *)TEST_BASE_UNC;
        KSEG0_FN(TEST_BASE)();
        ((volatile uint32_t *)TEST_BASE)[2] = 0xCCCCCCCC;  /* KSEG0 (cached) store */
        icache_read_code_line(TEST_LINE, s_codebuf);
        out[0] = s_codebuf[2];
        unc[2] = 0xDDDDDDDD;  /* KSEG1 (uncached) store */
        icache_read_code_line(TEST_LINE, s_codebuf);
        out[1] = s_codebuf[2];
    }

    static __attribute__((noinline)) void consecutive_fills_seq(uint32_t *out) {
        KSEG0_FN(TEST_BASE + 8)();  /* fill from word 2 */
        icache_read_tag_line(TEST_BASE, s_tagbuf);
        out[0] = s_tagbuf[0];
        KSEG0_FN(TEST_BASE)();  /* fill from word 0, same tag */
        icache_read_tag_line(TEST_BASE, s_tagbuf);
        out[1] = s_tagbuf[0];
    }

    /* out: [0] return value, [1] tag after refill, [2..5] code after
       refill, [6..9] code after the first fill. */
    static __attribute__((noinline)) void invalid_word_seq(uint32_t *out) {
        volatile uint32_t *unc = (volatile uint32_t *)TEST_BASE_UNC;
        int (*fn)(void) = KSEG0_FN(TEST_BASE);
        fn();
        icache_read_code_line(TEST_LINE, &out[6]);
        /* Version B to RAM */
        unc[0] = 0x24020002; unc[1] = MIPS_JR_RA;
        unc[2] = 0xBBBB0002; unc[3] = 0xBBBB0003;
        /* Invalidate words 0,1 then immediately fetch */
        icache_write_tag(TEST_BASE, 0xC);
        out[0] = fn();
        icache_read_tag_line(TEST_BASE, s_tagbuf);
        out[1] = s_tagbuf[0];
        icache_read_code_line(TEST_LINE, &out[2]);
    }

    static __attribute__((noinline)) void tag_write_seq(uint32_t *out) {
        KSEG0_FN(TEST_ALT)();
        icache_read_tag_line(TEST_BASE, s_tagbuf);
        out[0] = s_tagbuf[0];
        icache_write_tag(TEST_BASE, 0xF);
        icache_read_tag_line(TEST_BASE, s_tagbuf);
        out[1] = s_tagbuf[0];
    }

    static __attribute__((noinline)) void iblksz_sequential_seq(uint32_t *out) {
        icache_fill_with_biu((uint32_t)TEST_BASE, BIU_IBLKSZ_2WORD);
        icache_read_tag_line(TEST_BASE, s_tagbuf);
        out[0] = s_tagbuf[0];
        icache_fill_with_biu((uint32_t)(TEST_BASE + 8), BIU_IBLKSZ_2WORD);
        icache_read_tag_line(TEST_BASE, s_tagbuf);
        out[1] = s_tagbuf[0];
    }

    static __attribute__((noinline)) void iblksz_mismatch_seq(uint32_t *out) {
        icache_fill_with_biu((uint32_t)TEST_BASE, BIU_NORMAL);
        icache_read_tag_line(TEST_BASE, s_tagbuf);
        out[0] = s_tagbuf[0];
        icache_fill_with_biu((uint32_t)TEST_ALT, BIU_IBLKSZ_2WORD);
        icache_read_tag_line(TEST_BASE, s_tagbuf);
        out[1] = s_tagbuf[0];
    }

    static __attribute__((noinline)) void kseg1_seq(uint32_t *out) {
        volatile uint32_t *unc = (volatile uint32_t *)TEST_BASE_UNC;
        int (*cached)(void) = (int (*)(void))TEST_BASE;
        int (*uncached)(void) = (int (*)(void))TEST_BASE_UNC;
        out[0] = cached();
        unc[0] = 0x24020002;  /* addiu $v0, $zero, 2 */
        out[1] = uncached();  /* RAM: 2 */
        out[2] = cached();    /* the cached line: still 1 */
    }

    static __attribute__((noinline)) void otc_seq(uint32_t *out) {
        volatile uint32_t *unc = (volatile uint32_t *)((uint32_t)s_dmaArea | 0x20000000);
        uint32_t x2 = (uint32_t)&s_dmaArea[DMA_OTC + 1];
        int (*fn)(void) = (int (*)(void))&s_dmaArea[DMA_OTC - 2];
        out[0] = fn();
        icache_read_tag_line(x2, s_tagbuf);
        out[1] = s_tagbuf[0];
        uint32_t dpcr = DPCR;
        DPCR = dpcr | 0x08000000;
        HW_U32(0x1f8010e0) = x2 & 0xffffff;
        HW_U32(0x1f8010e4) = 2;
        HW_U32(0x1f8010e8) = 0x11000002;
        while (HW_U32(0x1f8010e8) & 0x01000000);
        DPCR = dpcr;
        out[2] = unc[DMA_OTC];
        out[3] = unc[DMA_OTC + 1];
        icache_read_tag_line(x2, s_tagbuf);
        out[4] = s_tagbuf[0];
        out[5] = fn();  /* cached line: 2; fresh RAM: 1 */
    }

    static __attribute__((noinline)) void gpu_seq(uint32_t *out) {
        volatile uint32_t *unc = (volatile uint32_t *)((uint32_t)s_dmaArea | 0x20000000);
        uint32_t addr = (uint32_t)&s_dmaArea[DMA_GPU];
        int (*fn)(void) = (int (*)(void))addr;
        out[0] = fn();
        icache_read_tag_line(addr, s_tagbuf);
        out[1] = s_tagbuf[0];
        uint32_t dir = (GPU_STATUS >> 29) & 3;
        GPU_STATUS = 0x04000000;
        while (!(GPU_STATUS & 0x04000000));
        GPU_DATA = 0xa0000000;
        GPU_DATA = (500 << 16) | 1000;
        GPU_DATA = (1 << 16) | 2;
        GPU_DATA = 0x24020001;  /* addiu $v0, $zero, 1 */
        while (!(GPU_STATUS & 0x04000000));
        GPU_DATA = 0xc0000000;
        GPU_DATA = (500 << 16) | 1000;
        GPU_DATA = (1 << 16) | 2;
        GPU_STATUS = 0x04000003;
        while (!(GPU_STATUS & 0x08000000));
        uint32_t dpcr = DPCR;
        DPCR = dpcr | 0x00000800;
        HW_U32(0x1f8010a0) = addr & 0x1fffffff;
        HW_U32(0x1f8010a4) = 0x00010001;
        HW_U32(0x1f8010a8) = 0x01000200;
        while (HW_U32(0x1f8010a8) & 0x01000000);
        DPCR = dpcr;
        GPU_STATUS = 0x04000000 | dir;
        out[2] = unc[DMA_GPU];
        icache_read_tag_line(addr, s_tagbuf);
        out[4] = s_tagbuf[0];
        out[5] = fn();  /* cached line: 2; fresh RAM: 1 */
    }

    /* For the channels that read from a device. Three i-cache lines from
       DMA_GPU on: the first sets $v0 to 1, the second to 2, the third
       returns. The DMA writes the second one. */
#define DEV_SLOT (DMA_GPU + 4)
#define DMA_REG(ch, off) HW_U32(0x1f801080 + (ch) * 16 + (off))
    static void dev_routine(void) {
        volatile uint32_t *unc = (volatile uint32_t *)((uint32_t)s_dmaArea | 0x20000000);
        for (int i = 0; i < 12; i++) unc[DMA_GPU + i] = MIPS_NOP;
        unc[DMA_GPU] = 0x24020001;      /* addiu $v0, $zero, 1 */
        unc[DEV_SLOT] = 0x24020002;     /* addiu $v0, $zero, 2 */
        unc[DMA_GPU + 8] = MIPS_JR_RA;
        icache_flush_all_tags();
    }

    /* out: [0] result before, [1] tag before, [2] RAM word 0 after, [3] DMA
       done, [4] tag after, [5] result after, [6] cached word 0 after. The
       routine is only called again when its line is still the cached one:
       what the DMA wrote may not be code. */
    static __attribute__((noinline)) void dev_seq(uint32_t ch, uint32_t bcr, uint32_t chcr, uint32_t *out) {
        volatile uint32_t *unc = (volatile uint32_t *)((uint32_t)s_dmaArea | 0x20000000);
        uint32_t addr = (uint32_t)&s_dmaArea[DEV_SLOT];
        int (*fn)(void) = KSEG0_FN(&s_dmaArea[DMA_GPU]);
        out[0] = fn();
        icache_read_tag_line(addr, s_tagbuf);
        out[1] = s_tagbuf[0];
        uint32_t dpcr = DPCR;
        DPCR = dpcr | (8 << (4 * ch));
        DMA_REG(ch, 0) = addr & 0x1fffffff;
        DMA_REG(ch, 4) = bcr;
        DMA_REG(ch, 8) = chcr;
        int n = 0;
        while ((DMA_REG(ch, 8) & 0x01000000) && n < 100000) n++;
        out[3] = n < 100000;
        DPCR = dpcr;
        out[2] = unc[DEV_SLOT];
        icache_read_tag_line(addr, s_tagbuf);
        out[4] = s_tagbuf[0];
        icache_read_code_line(CACHE_LINE_INDEX(addr), s_codebuf);
        out[6] = s_codebuf[0];
        out[5] = out[4] == out[1] ? fn() : 0;
    }

    static int dev_after_flush(void) {
        icache_flush_all_tags();
        return KSEG0_FN(&s_dmaArea[DMA_GPU])();
    }

    static void dev_print(const char *name) {
        ramsyscall_printf("=== %s overwrite, no flush ===\n", name);
        ramsyscall_printf("Before DMA:        %ld (expect 2)\n", s_results[0]);
        ramsyscall_printf("DMA done:          %ld, RAM %08lx (was 24020002)\n", s_results[3], s_results[2]);
        ramsyscall_printf("Tag before/after:  %08lx %08lx (match 1 before)\n", s_results[1], s_results[4]);
        ramsyscall_printf("Cached word:       %08lx (expect 24020002)\n", s_results[6]);
        ramsyscall_printf("After DMA:         %ld (expect 2)\n", s_results[5]);
    }

    static void mdec_put(uint32_t w) {
        int n = 0;
        while ((HW_U32(0x1f801824) & 0x40000000) && n < 100000) n++;
        HW_U32(0x1f801820) = w;
    }

    /* A black 8bit picture waits in the MDEC: every output word is 0. */
    static void mdec_black(void) {
        static const uint32_t scale[8] = {
            0x5a825a82, 0x5a825a82, 0x5a825a82, 0x5a825a82, 0x6a6d7d8a, 0x18f8471c, 0xb8e3e707, 0x82759592,
        };
        HW_U32(0x1f801824) = 0x80000000;
        for (int i = 0; i < 2000; i++) (void)HW_U32(0x1f801824);
        HW_U32(0x1f801824) = 0x60000000;
        mdec_put(0x40000001);
        for (int i = 0; i < 32; i++) mdec_put(0x08080808);
        mdec_put(0x60000000);
        for (int i = 0; i < 32; i++) mdec_put(i < 8 ? scale[i] : 0);
        mdec_put(0x28000020);
        for (int i = 0; i < 32; i++) mdec_put(0xfe000600); /* a block of DC -200h, then its end code */
        int n = 0;
        while (!(HW_U32(0x1f801824) & 0x08000000) && n < 100000) n++;
        for (n = 0; n < 5000; n++) (void)HW_U32(0x1f801824);
    }

#define SPUCNT HW_U16(0x1f801daa)
#define SPUSTAT HW_U16(0x1f801dae)
    static void spu_mode(uint32_t mode) {
        SPUCNT = (SPUCNT & ~0x30) | (mode << 4);
        int n = 0;
        while (((SPUSTAT & 0x30) != (mode << 4)) && n < 100000) n++;
    }
    static void spu_start(uint32_t mode) {
        spu_mode(0);
        HW_U16(0x1f801dac) = 4;
        HW_U16(0x1f801da6) = 0x10000 >> 3;
        spu_mode(mode);
        for (int i = 0; i < 5000; i++) (void)SPUSTAT;
    }
)

CESTER_BEFORE_ALL(icache_tests,
    s_interruptsWereEnabled = enterCriticalSection();
    syscall_flushCache();
)

CESTER_AFTER_ALL(icache_tests,
    syscall_flushCache();
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_BEFORE_EACH(icache_tests, testname, testindex,
)

CESTER_AFTER_EACH(icache_tests, testname, testindex,
)

/* =========================================================================
 * Fill pattern: entry word determines which words get filled.
 *
 * The i-cache fills sequentially from the accessed word to the end of
 * the line. No wrapping. This test verifies the per-word valid bits
 * for all 4 entry points with both IBLKSZ settings.
 *
 * Expected results:
 *   IBLKSZ=0 (2-word): 0x3  0xE  0xC  0x8
 *   IBLKSZ=1 (4-word): 0xF  0xE  0xC  0x8
 * ========================================================================= */
CESTER_TEST(fill_pattern, icache_tests,
    const char *names[] = { "IBLKSZ=0(2w)", "IBLKSZ=1(4w)" };
    static const uint32_t expected[2][4] = {
        { 0x3, 0xE, 0xC, 0x8 },
        { 0xF, 0xE, 0xC, 0x8 },
    };
    uint32_t valid[2][4];

    cester_assert_uint_eq(TEST_LINE, CACHE_LINE_INDEX(TEST_BASE));
    cester_assert_uint_eq(TEST_LINE, CACHE_LINE_INDEX(TEST_ALT));

    volatile uint32_t *unc = (volatile uint32_t *)TEST_BASE_UNC;
    unc[4] = MIPS_NOP;
    unc[5] = MIPS_NOP;

    UNCACHED(fill_pattern_seq)(s_results);

    ramsyscall_printf("=== Fill pattern (line %d) ===\n", TEST_LINE);
    ramsyscall_printf("             Word0 Word1 Word2 Word3\n");

    for (int b = 0; b < 2; b++) {
        ramsyscall_printf("%s: ", names[b]);
        for (int word = 0; word < 4; word++) {
            valid[b][word] = TAG_VALID(s_results[b * 4 + word]);
            ramsyscall_printf(" 0x%lx ", valid[b][word]);
        }
        ramsyscall_printf("\n");
    }

    for (int b = 0; b < 2; b++) {
        for (int word = 0; word < 4; word++) {
            cester_assert_uint_eq(expected[b][word], valid[b][word]);
        }
    }
)

/* =========================================================================
 * Tag stores physical address, not virtual.
 *
 * The tag holds the physical page of the fill. Reading the tag at
 * TEST_BASE's physical address, the match bit is set after a fill from
 * TEST_BASE and clear after a fill from TEST_ALT (same line, next page).
 * ========================================================================= */
CESTER_TEST(tag_is_physical, icache_tests,
    volatile uint32_t *unc = (volatile uint32_t *)TEST_BASE_UNC;
    volatile uint32_t *unc_alt = (volatile uint32_t *)TEST_ALT_UNC;
    unc[0] = MIPS_JR_RA; unc[1] = MIPS_NOP; unc[2] = MIPS_NOP; unc[3] = MIPS_NOP;
    unc_alt[0] = MIPS_JR_RA; unc_alt[1] = MIPS_NOP; unc_alt[2] = MIPS_NOP; unc_alt[3] = MIPS_NOP;

    ramsyscall_printf("=== Tag is physical address ===\n");

    /* Fill from TEST_BASE, then from TEST_ALT (same line, next physical page) */
    icache_flush_all_tags();
    UNCACHED(tag_is_physical_seq)(s_results);
    uint32_t base_match = TAG_MATCH(s_results[0]);
    ramsyscall_printf("BASE %08lx: valid=0x%lx match=%ld\n", TEST_BASE,
                      (uint32_t)TAG_VALID(s_results[0]), base_match);
    ramsyscall_printf("ALT  %08lx: valid=0x%lx match=%ld\n", TEST_ALT,
                      (uint32_t)TAG_VALID(s_results[1]), (uint32_t)TAG_MATCH(s_results[1]));

    cester_assert_uint_eq(1, base_match);
    cester_assert_uint_eq(0, TAG_MATCH(s_results[1]));
)

/* =========================================================================
 * Valid bits are per-word and fully controllable via TAG write.
 * ========================================================================= */
CESTER_TEST(valid_bits_controllable, icache_tests,
    ramsyscall_printf("=== Valid bits controllable ===\n");

    uint32_t patterns[] = { 0x0, 0x1, 0x2, 0x4, 0x8, 0x5, 0xA, 0xF };
    int n = sizeof(patterns) / sizeof(patterns[0]);

    UNCACHED(valid_bits_seq)(s_results);

    for (int i = 0; i < n; i++) {
        ramsyscall_printf("Wrote 0x%lx -> read 0x%lx\n",
                          patterns[i], (uint32_t)TAG_VALID(s_results[i]));
        cester_assert_uint_eq(patterns[i], TAG_VALID(s_results[i]));
    }
)

/* =========================================================================
 * Code words persist after tag invalidation.
 * ========================================================================= */
CESTER_TEST(code_survives_invalidation, icache_tests,
    ramsyscall_printf("=== Code survives invalidation ===\n");

    UNCACHED(code_survives_seq)(s_results);
    uint32_t *before = &s_results[0];
    uint32_t *after = &s_results[4];

    ramsyscall_printf("Before: %08lx %08lx %08lx %08lx\n",
                      before[0], before[1], before[2], before[3]);
    ramsyscall_printf("After:  %08lx %08lx %08lx %08lx\n",
                      after[0], after[1], after[2], after[3]);

    cester_assert_uint_eq(0xAAAA0000, after[0]);
    cester_assert_uint_eq(0xBBBB1111, after[1]);
    cester_assert_uint_eq(0xCCCC2222, after[2]);
    cester_assert_uint_eq(0xDDDD3333, after[3]);
)

/* =========================================================================
 * Stale cache / self-modifying code.
 *
 * The classic test: fill cache with code A, write code B to RAM via
 * uncached mirror (does NOT invalidate cache), execute again. The CPU
 * should serve stale code A from cache. After explicit flush, code B
 * should be served.
 *
 * Also tests per-word valid bit: clearing word 0's valid bit forces
 * a RAM fetch for that word, serving the new code B.
 * ========================================================================= */
CESTER_TEST(stale_cache, icache_tests,
    volatile uint32_t *unc = (volatile uint32_t *)TEST_BASE_UNC;

    ramsyscall_printf("=== Stale cache / SMC ===\n");

    /* Code A: return 1 */
    unc[0] = 0x24020001;  /* addiu $v0, $zero, 1 */
    unc[1] = MIPS_JR_RA;
    unc[2] = MIPS_NOP;
    unc[3] = MIPS_NOP;

    icache_flush_all_tags();
    UNCACHED(stale_cache_seq)(s_results);
    int r1 = s_results[0];
    int r2 = s_results[1];
    int r3 = s_results[2];

    ramsyscall_printf("Cache hit (stale): %ld (expect 1)\n", (uint32_t)r1);
    ramsyscall_printf("Stale after write: %ld (expect 1)\n", (uint32_t)r2);
    ramsyscall_printf("After invalidate:  %ld (expect 2)\n", (uint32_t)r3);

    cester_assert_uint_eq(1, r1);
    cester_assert_uint_eq(1, r2);
    cester_assert_uint_eq(2, r3);
)

/* =========================================================================
 * A miss at word 2 or 3 of a line whose tag matches and whose words 0 and 1 are
 * valid. The words before the entry keep their old code.
 * ========================================================================= */
CESTER_TEST(late_entry_keeps_earlier_words, icache_tests,
    volatile uint32_t *unc = (volatile uint32_t *)TEST_BASE_UNC;
    ramsyscall_printf("=== Late entry ===\n");
    for (uint32_t word = 2; word < 4; word++) {
        unc[0] = MIPS_JR_RA;
        unc[1] = MIPS_NOP;
        unc[2] = 0x24021111;
        unc[3] = 0x24022222;
        unc[4] = MIPS_NOP;
        icache_flush_all_tags();
        UNCACHED(late_entry_seq)(word, s_results);
        ramsyscall_printf("entry %ld: valid %lx -> %lx, code %08lx %08lx %08lx %08lx\n", word, (uint32_t)TAG_VALID(s_results[0]),
                          (uint32_t)TAG_VALID(s_results[1]), s_results[2], s_results[3], s_results[4], s_results[5]);
        cester_assert_uint_eq(0x3, TAG_VALID(s_results[0]));
        cester_assert_uint_eq(word == 2 ? 0xf : 0xb, TAG_VALID(s_results[1]));
        cester_assert_uint_eq(MIPS_JR_RA, s_results[2]);
        cester_assert_uint_eq(MIPS_NOP, s_results[3]);
        cester_assert_uint_eq(word == 2 ? MIPS_JR_RA : 0x24021111, s_results[4]);
        cester_assert_uint_eq(word == 2 ? 0x34000003 : MIPS_JR_RA, s_results[5]);
    }
)

/* =========================================================================
 * Aliases of one RAM word.
 *
 * KUSEG and KSEG0 addresses share the line: code cached through one runs
 * stale through the other. A 2MB RAM mirror has another physical page in its
 * tag, so running it misses, fetches the new code and evicts the line.
 * ========================================================================= */
CESTER_TEST(aliases, icache_tests,
    volatile uint32_t *unc = (volatile uint32_t *)TEST_BASE_UNC;
    static const uint32_t expect[4][2] = {{1, 1}, {1, 1}, {2, 2}, {2, 2}};
    uint32_t kuseg = TEST_BASE & 0x1fffffff;
    uint32_t mirror = TEST_BASE + 0x200000;
    uint32_t pairs[4][2] = {{TEST_BASE, kuseg}, {kuseg, TEST_BASE}, {TEST_BASE, mirror}, {mirror, TEST_BASE}};

    ramsyscall_printf("=== Aliases ===\n");
    for (int i = 0; i < 4; i++) {
        unc[0] = 0x24020001;  /* addiu $v0, $zero, 1 */
        unc[1] = MIPS_JR_RA;
        unc[2] = MIPS_NOP;
        unc[3] = MIPS_NOP;
        icache_flush_all_tags();
        UNCACHED(alias_seq)(pairs[i][0], pairs[i][1], s_results);
        ramsyscall_printf("fill %08lx: %ld, run %08lx: %ld (tag %08lx), back: %ld\n", pairs[i][0], s_results[0],
                          pairs[i][1], s_results[1], s_results[2], s_results[3]);
        cester_assert_uint_eq(1, s_results[0]);
        cester_assert_uint_eq(expect[i][0], s_results[1]);
        cester_assert_uint_eq(expect[i][1], s_results[3]);
    }
)

/* =========================================================================
 * Code in the BIOS ROM is cached when it runs from KSEG0. Only the words that
 * ran, a jump and its delay slot, are filled. The same code in RAM fills the
 * whole line (fill_pattern).
 * ========================================================================= */
CESTER_TEST(rom_is_cached, icache_tests,
    uint32_t addr = 0;
    ramsyscall_printf("=== ROM code ===\n");
    for (uint32_t a = 0xbfc10000; a < 0xbfc18000; a += 16) {
        if (HW_U32(a) == MIPS_JR_RA && HW_U32(a + 4) == MIPS_NOP) {
            addr = a - 0x20000000;
            break;
        }
    }
    ramsyscall_printf("jr $ra at %08lx\n", addr);
    cester_assert_uint_ne(0, addr);
    if (addr) {
        UNCACHED(rom_seq)(addr, s_results);
        ramsyscall_printf("before %08lx after %08lx code %08lx %08lx %08lx %08lx rom %08lx %08lx %08lx %08lx\n", s_results[0],
                          s_results[1], s_results[2], s_results[3], s_results[4], s_results[5], HW_U32(addr + 0x20000000),
                          HW_U32(addr + 0x20000004), HW_U32(addr + 0x20000008), HW_U32(addr + 0x2000000c));
        cester_assert_uint_eq(0, TAG_VALID(s_results[0]));
        cester_assert_uint_eq(0x3, TAG_VALID(s_results[1]));
        cester_assert_uint_eq(1, TAG_MATCH(s_results[1]));
        for (int i = 0; i < 2; i++) cester_assert_uint_eq(HW_U32(addr + 0x20000000 + i * 4), s_results[2 + i]);
        for (int i = 2; i < 4; i++) cester_assert_uint_eq(0xdead0000 | i, s_results[2 + i]);
    }
)

/* =========================================================================
 * Code in the ROM of a cartridge at 1F000000h is cached too when it runs from
 * KSEG0, and like the BIOS ROM only the words that ran are filled. The second
 * run takes a few cycles, where each run through KSEG1 reads the ROM again.
 * Needs a cartridge in the expansion port; only reads from it.
 * ========================================================================= */
CESTER_MAYBE_TEST(expansion_rom_is_cached, icache_tests,
    ramsyscall_printf("=== expansion ROM code ===\n");
    for (unsigned rom = 0; rom < 2; rom++) {
        uint32_t addr = 0;
        for (uint32_t a = rom ? 0xbf000100 : 0xbfc10000; a < (rom ? 0xbf01fff0 : 0xbfc18000); a += 4) {
            if (HW_U32(a) == MIPS_JR_RA && HW_U32(a + 4) == MIPS_NOP && (a & 12) == 0) {
                addr = a - 0x20000000;
                break;
            }
        }
        ramsyscall_printf("jr $ra at %08lx\n", addr);
        cester_assert_uint_ne(0, addr);
        if (!addr) continue;
        UNCACHED(rom_seq)(addr, s_results);
        ramsyscall_printf("before %08lx after %08lx code %08lx %08lx %08lx %08lx rom %08lx %08lx %08lx %08lx\n", s_results[0],
                          s_results[1], s_results[2], s_results[3], s_results[4], s_results[5], HW_U32(addr + 0x20000000),
                          HW_U32(addr + 0x20000004), HW_U32(addr + 0x20000008), HW_U32(addr + 0x2000000c));
        uint32_t times[4];
        UNCACHED(rom_time_seq)(addr, &times[0]);
        UNCACHED(rom_time_seq)(addr + 0x20000000, &times[2]);
        ramsyscall_printf("cycles %08lx: %ld then %ld, %08lx: %ld then %ld\n", addr, times[0], times[1], addr + 0x20000000, times[2], times[3]);
        cester_assert_uint_eq(0, TAG_VALID(s_results[0]));
        cester_assert_uint_eq(0x3, TAG_VALID(s_results[1]));
        cester_assert_uint_eq(1, TAG_MATCH(s_results[1]));
        for (int i = 0; i < 2; i++) cester_assert_uint_eq(HW_U32(addr + 0x20000000 + i * 4), s_results[2 + i]);
        for (int i = 2; i < 4; i++) cester_assert_uint_eq(0xdead0000 | i, s_results[2 + i]);
        cester_assert_uint_ge(times[0], times[1] + 30);
        cester_assert_uint_ge(times[2], times[1] + 30);
        cester_assert_uint_ge(times[3], times[1] + 30);
    }
)

/* =========================================================================
 * RAM writes do not affect the i-cache.
 *
 * Neither KSEG0 (cached) nor KSEG1 (uncached) stores modify i-cache
 * tags or code words. The i-cache is completely independent of the
 * data write path.
 * ========================================================================= */
CESTER_TEST(ram_writes_ignore_icache, icache_tests,
    volatile uint32_t *unc = (volatile uint32_t *)TEST_BASE_UNC;

    unc[0] = MIPS_JR_RA; unc[1] = MIPS_NOP;
    unc[2] = 0xAAAAAAAA; unc[3] = 0xBBBBBBBB;

    /* Write via KSEG0 (cached store), then via KSEG1 (uncached store) */
    icache_flush_all_tags();
    UNCACHED(ram_writes_seq)(s_results);

    ramsyscall_printf("=== RAM writes ignore i-cache ===\n");
    uint32_t after_kseg0 = s_results[0];
    ramsyscall_printf("After KSEG0 write: code[2]=0x%08lx (expect 0xAAAAAAAA)\n", after_kseg0);
    ramsyscall_printf("After KSEG1 write: code[2]=0x%08lx (expect 0xAAAAAAAA)\n", s_results[1]);

    cester_assert_uint_eq(0xAAAAAAAA, after_kseg0);
    cester_assert_uint_eq(0xAAAAAAAA, s_results[1]);
)

/* =========================================================================
 * Consecutive fills OR into valid bits.
 *
 * Filling from word 2 (valid=0xC) then from word 0 (same tag, fills
 * words 0-3) produces valid=0xF. The second fill adds missing words
 * without evicting existing ones.
 * ========================================================================= */
CESTER_TEST(consecutive_fills_compose, icache_tests,
    volatile uint32_t *unc = (volatile uint32_t *)TEST_BASE_UNC;
    unc[0] = MIPS_JR_RA; unc[1] = MIPS_NOP;
    unc[2] = MIPS_JR_RA; unc[3] = MIPS_NOP;

    ramsyscall_printf("=== Consecutive fills compose ===\n");

    icache_flush_all_tags();
    UNCACHED(consecutive_fills_seq)(s_results);
    ramsyscall_printf("After word-2 fill: valid=0x%lx\n", (uint32_t)TAG_VALID(s_results[0]));
    ramsyscall_printf("After word-0 fill: valid=0x%lx\n", (uint32_t)TAG_VALID(s_results[1]));

    cester_assert_uint_eq(0xF, TAG_VALID(s_results[1]));
)

/* =========================================================================
 * Invalid word with matching tag triggers full line refill.
 *
 * Manually set valid=0xC (words 0,1 invalid), write new code to RAM,
 * then fetch from word 0. The CPU detects the invalid word, refills
 * the ENTIRE line from RAM (not just the invalid words), and sets
 * valid=0xF.
 * ========================================================================= */
CESTER_TEST(invalid_word_full_refill, icache_tests,
    volatile uint32_t *unc = (volatile uint32_t *)TEST_BASE_UNC;

    /* Version A */
    unc[0] = 0x24020001; unc[1] = MIPS_JR_RA;
    unc[2] = 0xAAAA0002; unc[3] = 0xAAAA0003;

    /* Fill, write version B to RAM, invalidate words 0,1, fetch */
    icache_flush_all_tags();
    UNCACHED(invalid_word_seq)(s_results);
    int r = s_results[0];
    uint32_t post_valid = TAG_VALID(s_results[1]);
    uint32_t *post_code = &s_results[2];

    ramsyscall_printf("=== Invalid word -> full refill ===\n");
    ramsyscall_printf("Returned: %ld (1=stale, 2=fresh)\n", (uint32_t)r);
    ramsyscall_printf("Valid after refill: 0x%lx\n", post_valid);
    ramsyscall_printf("Word 2: 0x%08lx (%s)\n", post_code[2],
                      post_code[2] == 0xBBBB0002 ? "FRESH - full refill" : "STALE");

    cester_assert_uint_eq(2, r);
    cester_assert_uint_eq(0xF, post_valid);
    cester_assert_uint_eq(0xBBBB0002, post_code[2]);
)

/* =========================================================================
 * TAG write overwrites the address portion of the tag.
 *
 * TAG mode stores: (data & 0xF) | (offset & 0xFFFFF000). The write here is
 * at TEST_BASE's physical address, so the tag becomes TEST_BASE's page.
 * The address comes from the write OFFSET, not the data.
 * ========================================================================= */
CESTER_TEST(tag_write_sets_address, icache_tests,
    volatile uint32_t *unc_alt = (volatile uint32_t *)TEST_ALT_UNC;
    unc_alt[0] = MIPS_JR_RA; unc_alt[1] = MIPS_NOP;
    unc_alt[2] = MIPS_NOP; unc_alt[3] = MIPS_NOP;

    ramsyscall_printf("=== TAG write sets address ===\n");

    /* Prime from TEST_ALT (its page won't match a read at TEST_BASE),
       then a TAG write at line's offset overwrites address to match */
    icache_flush_all_tags();
    UNCACHED(tag_write_seq)(s_results);
    ramsyscall_printf("After fill from ALT: match=%ld\n", (uint32_t)TAG_MATCH(s_results[0]));
    cester_assert_uint_eq(0, TAG_MATCH(s_results[0]));

    ramsyscall_printf("After TAG write:     match=%ld\n", (uint32_t)TAG_MATCH(s_results[1]));
    cester_assert_uint_eq(1, TAG_MATCH(s_results[1]));
)

/* =========================================================================
 * IBLKSZ=0 sequential: two 2-word fills compose a full line.
 * ========================================================================= */
CESTER_TEST(iblksz_sequential, icache_tests,
    volatile uint32_t *unc = (volatile uint32_t *)TEST_BASE_UNC;
    unc[0] = MIPS_JR_RA; unc[1] = MIPS_NOP;
    unc[2] = MIPS_JR_RA; unc[3] = MIPS_NOP;

    ramsyscall_printf("=== IBLKSZ=0 sequential ===\n");

    icache_flush_all_tags();
    UNCACHED(iblksz_sequential_seq)(s_results);
    ramsyscall_printf("After word-0 (2w): valid=0x%lx\n", (uint32_t)TAG_VALID(s_results[0]));
    ramsyscall_printf("After word-2 (2w): valid=0x%lx\n", (uint32_t)TAG_VALID(s_results[1]));

    cester_assert_uint_eq(0xF, TAG_VALID(s_results[1]));
)

/* =========================================================================
 * Tag mismatch with IBLKSZ=0 evicts and fills only 2 words.
 * ========================================================================= */
CESTER_TEST(iblksz_mismatch, icache_tests,
    volatile uint32_t *unc = (volatile uint32_t *)TEST_BASE_UNC;
    volatile uint32_t *unc_alt = (volatile uint32_t *)TEST_ALT_UNC;
    unc[0] = MIPS_JR_RA; unc[1] = MIPS_NOP; unc[2] = MIPS_NOP; unc[3] = MIPS_NOP;
    unc_alt[0] = MIPS_JR_RA; unc_alt[1] = MIPS_NOP; unc_alt[2] = MIPS_NOP; unc_alt[3] = MIPS_NOP;

    ramsyscall_printf("=== IBLKSZ=0 mismatch ===\n");

    icache_flush_all_tags();
    UNCACHED(iblksz_mismatch_seq)(s_results);
    ramsyscall_printf("After A fill (4w): valid=0x%lx\n", (uint32_t)TAG_VALID(s_results[0]));
    ramsyscall_printf("After B fill (2w): valid=0x%lx\n", (uint32_t)TAG_VALID(s_results[1]));

    cester_assert_uint_eq(0x3, TAG_VALID(s_results[1]));
)

/* =========================================================================
 * BIU_CONFIG default value is 0x0001e988.
 * ========================================================================= */
CESTER_TEST(biu_default, icache_tests,
    uint32_t biu = icache_read_biu();
    ramsyscall_printf("=== BIU_CONFIG: 0x%08lx ===\n", biu);
    cester_assert_uint_eq(BIU_NORMAL, biu);
)

/* =========================================================================
 * Patched code called through KSEG1.
 *
 * Run code A through KSEG0 so it is cached, store code B over it, then
 * call the same routine through its KSEG1 alias: the fetch bypasses the
 * i-cache and runs B. The cached line is left alone, so a KSEG0 call
 * afterwards still runs A. Some games patch a library routine this way
 * and call it through its uncached alias instead of calling FlushCache.
 * ========================================================================= */
CESTER_TEST(kseg1_runs_patched_code, icache_tests,
    volatile uint32_t *unc = (volatile uint32_t *)TEST_BASE_UNC;

    ramsyscall_printf("=== KSEG1 call after patch ===\n");

    unc[0] = 0x24020001;  /* addiu $v0, $zero, 1 */
    unc[1] = MIPS_JR_RA;
    unc[2] = MIPS_NOP;
    unc[3] = MIPS_NOP;

    icache_flush_all_tags();
    UNCACHED(kseg1_seq)(s_results);
    icache_flush_all_tags();

    ramsyscall_printf("KSEG0 before patch: %ld (expect 1)\n", s_results[0]);
    ramsyscall_printf("KSEG1 after patch:  %ld (expect 2)\n", s_results[1]);
    ramsyscall_printf("KSEG0 after patch:  %ld (expect 1)\n", s_results[2]);

    cester_assert_uint_eq(1, s_results[0]);
    cester_assert_uint_eq(2, s_results[1]);
    cester_assert_uint_eq(1, s_results[2]);
)

/* =========================================================================
 * DMA writes do not invalidate the i-cache.
 *
 * Cache a routine, then overwrite one of its words with DMA channel 6
 * (OTC) and call it again through KSEG0 with no flush. The OTC writes
 * each word with the address of the word below it, and the lowest word
 * with 00ffffffh. The routine branches over that lowest word, and the
 * overwritten word's new value decodes as sll $zero, so running fresh
 * code returns 1 and running the cached line returns 2.
 *
 *   x1-8: beq $zero, $zero, x2
 *   x1-4: addiu $v0, $zero, 1     (delay slot)
 *   x1:   OTC end marker, never run
 *   x2:   addiu $v0, $zero, 2     (DMA: sll $zero)
 *   x3:   jr $ra
 *   x4:   nop
 * ========================================================================= */
CESTER_TEST(dma_keeps_stale_cache, icache_tests,
    volatile uint32_t *unc = (volatile uint32_t *)((uint32_t)s_dmaArea | 0x20000000);
    uint32_t phys_x1 = (uint32_t)&s_dmaArea[DMA_OTC] & 0x1fffffff;

    ramsyscall_printf("=== DMA overwrite, no flush ===\n");

    unc[DMA_OTC - 2] = 0x10000002;  /* beq $zero, $zero, +2 -> x2 */
    unc[DMA_OTC - 1] = 0x24020001;  /* addiu $v0, $zero, 1 */
    unc[DMA_OTC] = MIPS_NOP;
    unc[DMA_OTC + 1] = 0x24020002;  /* addiu $v0, $zero, 2 */
    unc[DMA_OTC + 2] = MIPS_JR_RA;
    unc[DMA_OTC + 3] = MIPS_NOP;

    icache_flush_all_tags();
    UNCACHED(otc_seq)(s_results);
    icache_flush_all_tags();
    int (*fn)(void) = (int (*)(void))&s_dmaArea[DMA_OTC - 2];
    int r3 = fn();  /* after flush: 1 */

    ramsyscall_printf("Before DMA:        %ld (expect 2)\n", s_results[0]);
    ramsyscall_printf("RAM after DMA:     %08lx %08lx (expect 00ffffff %08lx)\n", s_results[2], s_results[3], phys_x1);
    ramsyscall_printf("Tag before/after:  %08lx %08lx (match 1 before)\n", s_results[1], s_results[4]);
    ramsyscall_printf("After DMA:         %ld (expect 2)\n", s_results[5]);
    ramsyscall_printf("After flush:       %ld (expect 1)\n", (uint32_t)r3);

    cester_assert_uint_eq(2, s_results[0]);
    cester_assert_uint_eq(1, TAG_MATCH(s_results[1]));
    cester_assert_uint_eq(s_results[1], s_results[4]);
    cester_assert_uint_eq(0x00ffffff, s_results[2]);
    cester_assert_uint_eq(phys_x1, s_results[3]);
    cester_assert_uint_eq(2, s_results[5]);
    cester_assert_uint_eq(1, r3);
)

/* =========================================================================
 * GPU DMA writes do not invalidate the i-cache either.
 *
 * Same check as dma_keeps_stale_cache with DMA channel 2 reading VRAM
 * back to RAM, which can write any value: a word holding
 * addiu $v0, $zero, 1 is uploaded to VRAM, then read back by DMA over
 * the routine's first word.
 *
 * Skipped in emulator runs: PCSX-Redux flushes the line on this DMA.
 * ========================================================================= */
CESTER_MAYBE_TEST(gpu_dma_keeps_stale_cache, icache_tests,
    volatile uint32_t *unc = (volatile uint32_t *)((uint32_t)s_dmaArea | 0x20000000);

    ramsyscall_printf("=== GPU DMA overwrite, no flush ===\n");

    unc[DMA_GPU] = 0x24020002;  /* addiu $v0, $zero, 2 */
    unc[DMA_GPU + 1] = MIPS_JR_RA;
    unc[DMA_GPU + 2] = MIPS_NOP;
    unc[DMA_GPU + 3] = MIPS_NOP;

    icache_flush_all_tags();
    UNCACHED(gpu_seq)(s_results);
    icache_flush_all_tags();
    int (*fn)(void) = (int (*)(void))&s_dmaArea[DMA_GPU];
    int r3 = fn();  /* after flush: 1 */

    ramsyscall_printf("Before DMA:        %ld (expect 2)\n", s_results[0]);
    ramsyscall_printf("RAM after DMA:     %08lx (expect 24020001)\n", s_results[2]);
    ramsyscall_printf("Tag before/after:  %08lx %08lx (match 1 before)\n", s_results[1], s_results[4]);
    ramsyscall_printf("After DMA:         %ld (expect 2)\n", s_results[5]);
    ramsyscall_printf("After flush:       %ld (expect 1)\n", (uint32_t)r3);

    cester_assert_uint_eq(2, s_results[0]);
    cester_assert_uint_eq(1, TAG_MATCH(s_results[1]));
    cester_assert_uint_eq(s_results[1], s_results[4]);
    cester_assert_uint_eq(0x24020001, s_results[2]);
    cester_assert_uint_eq(2, s_results[5]);
    cester_assert_uint_eq(1, r3);
)

/* =========================================================================
 * The channels that read from a device leave the i-cache alone as well: MDEC
 * output (DMA1), CD-ROM (DMA3) and SPU (DMA4).
 *
 * DMA1 writes the black output of the MDEC, which is a nop as an opcode, and
 * DMA4 writes addiu $v0, $zero, 1 out of SPU RAM. After a flush, both make the
 * routine return 1. DMA3 runs without a disc command, so it writes whatever
 * the sector buffer holds. That may not be code, so there is no call after the
 * flush: RAM and the cached word are compared instead.
 *
 * The DMA3 and DMA4 cases are skipped in emulator runs: PCSX-Redux flushes
 * the lines on those.
 * ========================================================================= */
CESTER_TEST(mdec_dma_keeps_stale_cache, icache_tests,
    mdec_black();
    dev_routine();
    UNCACHED(dev_seq)(1, 0x00010004, 0x01000200, s_results);
    HW_U32(0x1f801824) = 0x80000000;
    int flushed = s_results[2] == 0 ? dev_after_flush() : 0;
    dev_print("MDEC DMA");
    ramsyscall_printf("After flush:       %d (expect 1)\n", flushed);
    cester_assert_uint_eq(2, s_results[0]);
    cester_assert_uint_eq(1, TAG_MATCH(s_results[1]));
    cester_assert_uint_eq(1, s_results[3]);
    cester_assert_uint_eq(0, s_results[2]);
    cester_assert_uint_eq(s_results[1], s_results[4]);
    cester_assert_uint_eq(0x24020002, s_results[6]);
    cester_assert_uint_eq(2, s_results[5]);
    cester_assert_int_eq(1, flushed);
)

CESTER_MAYBE_TEST(cdrom_dma_keeps_stale_cache, icache_tests,
    dev_routine();
    HW_U8(0x1f801800) = 0;
    HW_U8(0x1f801803) = 0x80; /* BFRD */
    UNCACHED(dev_seq)(3, 0x00010004, 0x11000000, s_results);
    HW_U8(0x1f801800) = 0;
    HW_U8(0x1f801803) = 0;
    icache_flush_all_tags();
    dev_print("CD-ROM DMA");
    cester_assert_uint_eq(2, s_results[0]);
    cester_assert_uint_eq(1, TAG_MATCH(s_results[1]));
    cester_assert_uint_eq(1, s_results[3]);
    cester_assert_uint_ne(0x24020002, s_results[2]);
    cester_assert_uint_eq(s_results[1], s_results[4]);
    cester_assert_uint_eq(0x24020002, s_results[6]);
    cester_assert_uint_eq(2, s_results[5]);
)

CESTER_MAYBE_TEST(spu_dma_keeps_stale_cache, icache_tests,
    static uint32_t s_words[32];
    for (int i = 0; i < 32; i++) s_words[i] = 0x24020001; /* addiu $v0, $zero, 1 */
    uint16_t cnt = SPUCNT;
    uint16_t addr = HW_U16(0x1f801da6);
    uint16_t tctrl = HW_U16(0x1f801dac);
    SPUCNT = 0xc000;
    spu_start(2);
    uint32_t dpcr = DPCR;
    DPCR = dpcr | 0x00080000;
    DMA_REG(4, 0) = (uint32_t)s_words & 0x1fffffff;
    DMA_REG(4, 4) = 0x00080004;
    DMA_REG(4, 8) = 0x01000201;
    int n = 0;
    while ((DMA_REG(4, 8) & 0x01000000) && n < 100000) n++;
    while ((SPUSTAT & 0x0400) && n < 200000) n++;
    for (n = 0; n < 5000; n++) (void)SPUSTAT;
    DPCR = dpcr;
    uint32_t dev4 = HW_U32(0x1f801014);
    HW_U32(0x1f801014) = 0x220931e1; /* reads of SPU RAM need slower strobes */
    spu_start(3);
    dev_routine();
    UNCACHED(dev_seq)(4, 0x00010004, 0x01000200, s_results);
    spu_mode(0);
    HW_U32(0x1f801014) = dev4;
    HW_U16(0x1f801dac) = tctrl;
    HW_U16(0x1f801da6) = addr;
    SPUCNT = cnt;
    int flushed = s_results[2] == 0x24020001 ? dev_after_flush() : 0;
    dev_print("SPU DMA");
    ramsyscall_printf("After flush:       %d (expect 1)\n", flushed);
    cester_assert_uint_eq(2, s_results[0]);
    cester_assert_uint_eq(1, TAG_MATCH(s_results[1]));
    cester_assert_uint_eq(1, s_results[3]);
    cester_assert_uint_eq(0x24020001, s_results[2]);
    cester_assert_uint_eq(s_results[1], s_results[4]);
    cester_assert_uint_eq(0x24020002, s_results[6]);
    cester_assert_uint_eq(2, s_results[5]);
    cester_assert_int_eq(1, flushed);
)

/* =========================================================================
 * Code words written into the cache data array are what the CPU executes.
 *
 * The probes above prove the data array STORES a code word written in
 * isolation. These call the line afterwards, so they also show whether the
 * instruction fetch takes a hit on it.
 *
 * exec_poked_word: a routine returning 1 is filled into the cache, then its
 * first word is overwritten in the data array, isolated, with
 * addiu $v0, $zero, 2. RAM still holds the 1. The call returns 2: the write
 * leaves the line valid and the fetch serves the poked word.
 *
 * exec_poked_line: RAM holds a routine returning 7. The cache is flushed and
 * a different routine (addiu $v0, $a0, 3) is written into all four words of
 * the line, then its tag. With the tag valid and pointing at TEST_BASE's page
 * the call returns a0 + 3, code that is in no RAM. Two controls must fall
 * through to RAM and return 7: the tag valid bits all clear, and the tag valid
 * but pointing at TEST_ALT's page.
 * ========================================================================= */
CESTER_BODY(
    /* out: [0] before the poke, [1] after the poke, [2] after the poke and a
       tag rewrite, [3] RAM word 0 after all that. */
    static __attribute__((noinline)) void exec_poked_word_seq(uint32_t *out) {
        volatile uint32_t *unc = (volatile uint32_t *)TEST_BASE_UNC;
        int (*fn)(void) = KSEG0_FN(TEST_BASE);
        out[0] = fn();
        icache_write_code_word(TEST_LINE * 4 + 0, 0x24020002);
        out[1] = fn();
        icache_write_code_word(TEST_LINE * 4 + 0, 0x24020003);
        icache_write_tag(TEST_BASE, 0xF);
        out[2] = fn();
        out[3] = unc[0];
    }

    typedef int (*arg_fn_t)(int);

    /* out: [0] valid tag on TEST_BASE, [1] tag valid bits 0, [2] valid tag on
       TEST_ALT, [3] RAM word 0. */
    static __attribute__((noinline)) void exec_poked_line_seq(uint32_t *out) {
        volatile uint32_t *unc = (volatile uint32_t *)TEST_BASE_UNC;
        uint32_t a = TEST_BASE;
        __asm__("" : "+r"(a));
        arg_fn_t fn = (arg_fn_t)a;
        static const uint32_t body[4] = {
            0x24820003, /* addiu $v0, $a0, 3 */
            MIPS_JR_RA,
            MIPS_NOP,
            MIPS_NOP,
        };
        const uint32_t tags[3] = { TEST_BASE, TEST_BASE, TEST_ALT };
        const uint32_t valid[3] = { 0xF, 0x0, 0xF };
        for (int i = 0; i < 3; i++) {
            icache_flush_all_tags();
            for (int w = 0; w < 4; w++) icache_write_code_word(TEST_LINE * 4 + w, body[w]);
            icache_write_tag(tags[i], valid[i]);
            out[i] = fn(39);
        }
        out[3] = unc[0];
    }
)

CESTER_TEST(exec_poked_word, icache_tests,
    volatile uint32_t *unc = (volatile uint32_t *)TEST_BASE_UNC;

    ramsyscall_printf("=== Execute a word poked into the cache ===\n");

    unc[0] = 0x24020001;  /* addiu $v0, $zero, 1 */
    unc[1] = MIPS_JR_RA;
    unc[2] = MIPS_NOP;
    unc[3] = MIPS_NOP;

    icache_flush_all_tags();
    UNCACHED(exec_poked_word_seq)(s_results);

    ramsyscall_printf("Filled:            %ld (expect 1)\n", s_results[0]);
    ramsyscall_printf("Poked:             %ld (expect 2)\n", s_results[1]);
    ramsyscall_printf("Poked + tag:       %ld (expect 3)\n", s_results[2]);
    ramsyscall_printf("RAM word 0:        %08lx (expect 24020001)\n", s_results[3]);

    cester_assert_uint_eq(1, s_results[0]);
    cester_assert_uint_eq(2, s_results[1]);
    cester_assert_uint_eq(3, s_results[2]);
    cester_assert_uint_eq(0x24020001, s_results[3]);
)

CESTER_TEST(exec_poked_line, icache_tests,
    volatile uint32_t *unc = (volatile uint32_t *)TEST_BASE_UNC;

    ramsyscall_printf("=== Execute a line that only exists in the cache ===\n");

    unc[0] = 0x24020007;  /* addiu $v0, $zero, 7 */
    unc[1] = MIPS_JR_RA;
    unc[2] = MIPS_NOP;
    unc[3] = MIPS_NOP;

    UNCACHED(exec_poked_line_seq)(s_results);
    icache_flush_all_tags();

    ramsyscall_printf("Tag valid, own page:   %ld (expect 42, 7 = RAM)\n", s_results[0]);
    ramsyscall_printf("Tag valid bits 0:      %ld (expect 7)\n", s_results[1]);
    ramsyscall_printf("Tag on TEST_ALT page:  %ld (expect 7)\n", s_results[2]);
    ramsyscall_printf("RAM word 0:            %08lx (expect 24020007)\n", s_results[3]);

    cester_assert_uint_eq(42, s_results[0]);
    cester_assert_uint_eq(7, s_results[1]);
    cester_assert_uint_eq(7, s_results[2]);
    cester_assert_uint_eq(0x24020007, s_results[3]);
)
