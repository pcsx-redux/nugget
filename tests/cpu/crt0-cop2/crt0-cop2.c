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

#include <stdint.h>

#include "common/hardware/cop2.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

// A loader can start a program with COP2 disabled in SR, and crt0 has to turn
// it on before the constructors. The constructor below goes through crt0 a
// second time with COP2 off, and records what it finds there.

#define SR_CU2 0x40000000

CESTER_BODY(
    void _start(void);

    static uint32_t readSR(void) {
        uint32_t sr;
        asm volatile("mfc0 %0, $12\nnop" : "=r"(sr));
        return sr;
    }
    static void writeSR(uint32_t sr) { asm volatile("mtc0 %0, $12\nnop\nnop" : : "r"(sr)); }

    // Initialized, so they are out of the bss crt0 clears on the second pass.
    static uint32_t s_pass = 1;
    static uint32_t s_before = 0xffffffff;
    static uint32_t s_after = 0;
    static uint32_t s_lzcr = 0xffffffff;

    __attribute__((constructor)) static void reenterCrt0(void) {
        if (s_pass == 1) {
            s_pass = 2;
            writeSR(readSR() & ~SR_CU2);
            s_before = readSR();
            _start();
        }
        s_after = readSR();
        // With COP2 off this would raise a coprocessor unusable exception.
        if (s_after & SR_CU2) {
            cop2_put(COP2_LZCS, 0x00010000);
            cop2_get(COP2_LZCR, s_lzcr);
        }
    }
)

CESTER_TEST(crt0_enables_cop2, test_instance,
    cester_assert_uint_eq(2, s_pass);
    cester_assert_uint_eq(0, s_before & SR_CU2);
    cester_assert_uint_eq(SR_CU2, s_after & SR_CU2);
)

CESTER_TEST(crt0_keeps_the_rest_of_sr, test_instance,
    cester_assert_uint_eq(s_before, s_after & ~SR_CU2);
)

CESTER_TEST(gte_works_in_a_constructor, test_instance,
    cester_assert_uint_eq(15, s_lzcr);
)
