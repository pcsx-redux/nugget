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
 * bank. The DMA reads FFFFFFFFh there, so it sends 255 words of it and then
 * finds the normal end marker. The CPU can read leftovers from the bus as well.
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
        R32(A_DICR) = 0;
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
        R32(A_DICR) = 0;
        return r;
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

CESTER_MAYBE_TEST(high_address_with_the_8mb_window, list_end_window,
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
