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

/* A linked list can end at an address with bit 23 set only while that address
 * is outside the RAM window of DRAM_CTRL (1F801060h). With the usual 8MB window
 * the DMA stops there with an error. With bits 8-11 all set the window is 16MB:
 * 800000h is then a node like any other. Consoles have no RAM in that second
 * bank. The DMA still finds the normal end marker there and stops without an
 * error. A CPU load can return leftovers from the bus.
 */

CESTER_BODY(
#define R32(a) (*(volatile uint32_t *)(a))
#define DRAM_CTRL 0xbf801060
#define A_DPCR 0xbf8010f0
#define A_DICR 0xbf8010f4
#define A_MADR 0xbf8010a0
#define A_CHCR 0xbf8010a8
#define GP1 0xbf801814

    static uint32_t s_list[8] __attribute__((aligned(16)));

    struct End {
        uint32_t dicr;
        uint32_t madr;
        uint32_t texpage; // GPUSTAT bits 0-3: the last node that reached the GPU
        int done;
    };

    // Two nodes that set the texture page to 5 and then to page, and the end marker.
    static struct End sendList(uint32_t end, uint32_t page) {
        struct End r;
        s_list[0] = 0x01000000 | ((uint32_t)&s_list[4] & 0xffffff);
        s_list[1] = 0xe1000405;
        s_list[4] = 0x01000000 | end;
        s_list[5] = 0xe1000400 | page;
        R32(GP1) = 0x01000000;
        R32(GP1) = 0x04000002;
        R32(A_DICR) = 0x7f000000;
        R32(A_MADR) = (uint32_t)s_list & 0xffffff;
        R32(0xbf8010a4) = 0;
        R32(A_CHCR) = 0x01000401;
        unsigned polls = 0;
        while ((R32(A_CHCR) & 0x01000000) && polls < 100000) polls++;
        r.done = polls < 100000;
        r.dicr = R32(A_DICR);
        r.madr = R32(A_MADR);
        if (!r.done) R32(A_CHCR) = 0x401;
        for (unsigned i = 0; i < 1000; i++) (void)R32(GP1);
        r.texpage = R32(GP1) & 15;
        R32(A_DICR) = 0x7f000000;
        return r;
    }

#define GP0 0xbf801810
#define SIDE 32
#define WORDS (SIDE * SIDE / 2)
    static uint32_t s_node[4] __attribute__((aligned(16)));
    static uint32_t s_fake[256] __attribute__((aligned(16)));
    static uint32_t s_vram[WORDS];
    static struct End s_end;

    static int waitFor(uint32_t bits) {
        for (unsigned i = 0; i < 1000000; i++) if ((R32(GP1) & bits) == bits) return 1;
        return 0;
    }

    // A node with the header of an upload of 32x32 pixels, linked to next. What the
    // DMA gets there ends up in VRAM. The CPU then sends the words that are
    // still missing, as many as it takes, and the picture is read back.
    // Returns the number of words sent by the CPU, more than WORDS for a timeout.
    static unsigned uploadList(uint32_t next) {
        s_node[0] = 0x03000000 | (next & 0xffffff);
        s_node[1] = 0xa0000000;
        s_node[2] = 0;
        s_node[3] = SIDE | (SIDE << 16);
        for (unsigned i = 0; i < WORDS; i++) s_vram[i] = 0;
        R32(GP1) = 0x01000000;
        R32(GP1) = 0x04000002;
        R32(A_DICR) = 0x7f000000;
        R32(A_MADR) = (uint32_t)s_node & 0xffffff;
        R32(0xbf8010a4) = 0;
        // The VBlank leaves the GPU the most time for a node this long.
        R32(0xbf801070) = ~1;
        for (unsigned i = 0; i < 1000000 && !(R32(0xbf801070) & 1); i++);
        R32(A_CHCR) = 0x01000401;
        unsigned polls = 0;
        while ((R32(A_CHCR) & 0x01000000) && polls < 100000) polls++;
        s_end.done = polls < 100000;
        s_end.dicr = R32(A_DICR);
        s_end.madr = R32(A_MADR);
        R32(A_CHCR) = 0x401;
        R32(A_DICR) = 0x7f000000;
        R32(GP1) = 0x04000001;
        for (unsigned i = 0; i < 1000; i++) (void)R32(GP1);
        unsigned sent = 0;
        while (!(R32(GP1) & 0x04000000) && sent < WORDS) {
            R32(GP0) = 0xc0de0000 | sent++;
            for (unsigned i = 0; i < 100; i++) (void)R32(GP1);
        }
        if (!waitFor(0x04000000)) { R32(GP1) = 0x01000000; return 0xffff; }
        R32(GP0) = 0xc0000000;
        R32(GP0) = 0;
        R32(GP0) = SIDE | (SIDE << 16);
        if (!waitFor(0x08000000)) return 0xfffe;
        for (unsigned i = 0; i < WORDS; i++) s_vram[i] = R32(GP0);
        return sent;
    }

    static int s_interruptsWereEnabled;
    static uint32_t s_oldDram;
    static uint32_t s_oldDPCR;
    static uint32_t s_oldIMASK;
)

CESTER_BEFORE_ALL(list_end_window,
    s_interruptsWereEnabled = enterCriticalSection();
    s_oldIMASK = R32(0xbf801074);
    s_oldDPCR = R32(A_DPCR);
    s_oldDram = R32(DRAM_CTRL) & 0xffff;
    R32(0xbf801074) = 0;
    R32(A_DPCR) = s_oldDPCR | 0x800;
)

CESTER_AFTER_ALL(list_end_window,
    R32(DRAM_CTRL) = s_oldDram;
    R32(GP1) = 0x01000000;
    R32(GP1) = 0x04000000;
    R32(A_DPCR) = s_oldDPCR;
    R32(0xbf801070) = 0;
    R32(0xbf801074) = s_oldIMASK;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(end_marker, list_end_window,
    struct End r = sendList(0xffffff, 1);
    cester_assert_int_eq(1, r.done);
    cester_assert_uint_eq(0, r.dicr);
    cester_assert_uint_eq(0xffffff, r.madr);
    cester_assert_uint_eq(1, r.texpage);
)

CESTER_TEST(high_address_with_the_8mb_window, list_end_window,
    cester_assert_uint_eq(0x0b00, s_oldDram & 0x0f00);
    struct End a = sendList(0x800000, 2);
    struct End b = sendList(0x900000, 3);
    cester_assert_int_eq(1, a.done);
    cester_assert_uint_eq(0x80008000, a.dicr);
    cester_assert_uint_eq(0x800000, a.madr);
    cester_assert_uint_eq(2, a.texpage);
    cester_assert_int_eq(1, b.done);
    cester_assert_uint_eq(0x80008000, b.dicr);
    cester_assert_uint_eq(0x900000, b.madr);
    cester_assert_uint_eq(3, b.texpage);
)

CESTER_MAYBE_TEST(high_address_with_the_16mb_window, list_end_window,
    R32(DRAM_CTRL) = (s_oldDram & ~0x0f00) | 0x0f00;
    uint32_t window = R32(DRAM_CTRL) & 0x0f00;
    uint32_t header = R32(0xa0800000);
    struct End end = sendList(0xffffff, 1);
    struct End a = sendList(0x800000, 2);
    struct End b = sendList(0x900000, 3);
    R32(DRAM_CTRL) = s_oldDram;
    ramsyscall_printf("CPU load from 800000h: %08x\n", header);
    cester_assert_uint_eq(0x0f00, window);
    cester_assert_int_eq(1, end.done);
    cester_assert_uint_eq(0, end.dicr);
    cester_assert_uint_eq(0xffffff, end.madr);
    cester_assert_uint_eq(1, end.texpage);
    cester_assert_int_eq(1, a.done);
    cester_assert_uint_eq(0, a.dicr);
    cester_assert_uint_eq(0xffffff, a.madr);
    cester_assert_uint_eq(2, a.texpage);
    cester_assert_int_eq(1, b.done);
    cester_assert_uint_eq(0, b.dicr);
    cester_assert_uint_eq(0xffffff, b.madr);
    cester_assert_uint_eq(3, b.texpage);
)

// With a 2MB or 4MB window the list stops at the end of that window, at addresses
// that are mirrors of RAM in the 8MB window. The nodes in RAM set the texture page.
CESTER_MAYBE_TEST(end_of_the_smaller_windows, list_end_window,
    static const uint32_t windows[3] = {0x0b00, 0x0300, 0x0800};
    static const uint32_t sizes[3] = {0x800000, 0x400000, 0x200000};
    static const uint32_t ends[6] = {0x1ffff0, 0x200000, 0x50506a, 0x400000, 0x7ffff0, 0x800000};
    static const uint32_t pages[6] = {7, 5, 6, 5, 7, 0};
    volatile uint32_t *zero = (volatile uint32_t *)0xa0000000;
    volatile uint32_t *middle = (volatile uint32_t *)0xa0105068;
    volatile uint32_t *top = (volatile uint32_t *)0xa01ffff0;
    unsigned wrong = 0;
    unsigned errors = 0;
    for (unsigned w = 0; w < 3; w++) for (unsigned i = 0; i < 6; i++) {
        uint32_t saved[6] = {zero[0], zero[1], middle[0], middle[1], top[0], top[1]};
        zero[0] = 0x01ffffff; zero[1] = 0xe1000405;
        middle[0] = 0x01ffffff; middle[1] = 0xe1000406;
        top[0] = 0x01ffffff; top[1] = 0xe1000407;
        R32(DRAM_CTRL) = (s_oldDram & ~0x0f00) | windows[w];
        struct End r = sendList(ends[i], 2);
        R32(DRAM_CTRL) = s_oldDram;
        zero[0] = saved[0]; zero[1] = saved[1];
        middle[0] = saved[2]; middle[1] = saved[3];
        top[0] = saved[4]; top[1] = saved[5];
        int inside = ends[i] < sizes[w];
        if (!inside) errors++;
        if (r.done && r.dicr == (inside ? 0 : 0x80008000) && r.madr == (inside ? 0xffffff : ends[i]) && r.texpage == (inside ? pages[i] : 2)) continue;
        wrong++;
        ramsyscall_printf("window %08x end %08x: done %d dicr %08x madr %08x page %d\n", windows[w], ends[i], r.done, r.dicr, r.madr, r.texpage);
    }
    cester_assert_uint_eq(10, errors);
    cester_assert_uint_eq(0, wrong);
)

// The missing bank reads as FFFFFFFFh. As a node that is a count of 255, 255 words
// of ones and the end marker. A node of 255 words in RAM shows how many of them
// get through: all on the v2 GPU, in VBlank, and 223 on the v0 GPU, as the DMA
// doesn't wait for the GPU inside a node. Nothing drives the bus, so now and then
// some bits read 0 and the list goes on somewhere else. Those runs are printed,
// and must be the exception. The node in RAM has none.
CESTER_MAYBE_TEST(words_from_the_missing_bank, list_end_window,
#define PLACES 4
#define REPEATS 100
    static const uint32_t places[PLACES] = {0, 0x800000, 0x900000, 0x812340};
    R32(GP1) = 0x10000007;
    int v2 = (R32(GP0) & 0xffffff) == 2;
    unsigned all = v2 ? 255 : 223;
    for (unsigned i = 0; i < 256; i++) s_fake[i] = 0x12340000 | i;
    s_fake[0] = 0xffffffff;
    for (unsigned i = 0; i < PLACES; i++) {
        unsigned normal = 0;
        unsigned ended = 0;
        unsigned printed = 0;
        for (unsigned rep = 0; rep < REPEATS; rep++) {
            R32(DRAM_CTRL) = (s_oldDram & ~0x0f00) | 0x0f00;
            unsigned sent = uploadList(i ? places[i] : (uint32_t)s_fake);
            R32(DRAM_CTRL) = s_oldDram;
            int end = s_end.done && s_end.madr == 0xffffff && s_end.dicr == 0;
            ended += end;
            unsigned got = sent > WORDS ? 0xffff : WORDS - sent;
            unsigned wrong = 0;
            unsigned at = 0;
            for (unsigned w = 0; w < WORDS && w < got; w++) {
                if (i ? s_vram[w] != 0xffffffff : (s_vram[w] >> 16) != 0x1234) if (!wrong++) at = w;
            }
            if (end && got == all && !wrong) { normal++; continue; }
            if (printed++ < 8) ramsyscall_printf("  odd one %d: words %d, ended %d, madr %08x dicr %08x, other than ones %d, from word %d: %08x %08x %08x %08x, last %08x\n",
                rep, got, s_end.done, s_end.madr, s_end.dicr, wrong, at, s_vram[at], s_vram[(at + 1) % WORDS], s_vram[(at + 2) % WORDS], s_vram[(at + 3) % WORDS], s_vram[WORDS - 1]);
        }
        ramsyscall_printf("GPU v%d, node at %08x: %d lists, %d ended, %d with %d words of ones\n", v2 ? 2 : 0, places[i], REPEATS, ended, normal, all);
        cester_assert_uint_ge(normal, i ? REPEATS * 3 / 4 : REPEATS);
    }
)
