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

// SPU registers are 16 bits wide. A word load gives two of them, a byte load half of one.

#include <stdint.h>

#include "common/hardware/spu.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

#define VOICE1 0x1f801c10u

// clang-format off

CESTER_BODY(
static uint32_t word(uint32_t address) { return *(volatile uint32_t *)address; }
static uint32_t half(uint32_t address) { return *(volatile uint16_t *)address; }
static uint32_t byte(uint32_t address) { return *(volatile uint8_t *)address; }

// Voice registers that hold still, and some of the reverb and the main ones.
static const uint32_t c_words[6] = {VOICE1, VOICE1 + 4, VOICE1 + 8, 0x1f801dc0, 0x1f801dfc, 0x1f801da4};
)

CESTER_TEST(loads_of_every_width_agree, spu_register_width,
    SPU_CTRL = 0xc000;
    SPU_VOICES[1].adsrHi = 0;
    SPU_KEY_OFF_LOW = 2;
    for (int i = 0; i < 6; i++) {
        const uint32_t address = c_words[i];
        *(volatile uint16_t *)address = 0x1234 + 0x0101 * i;
        *(volatile uint16_t *)(address + 2) = 0x2b6d + 0x0101 * i;
    }
    for (int i = 0; i < 6; i++) {
        const uint32_t address = c_words[i];
        const uint32_t low = half(address);
        const uint32_t high = half(address + 2);
        const uint32_t both = word(address);
        const uint32_t bytes = byte(address) | byte(address + 1) << 8 | byte(address + 2) << 16 | byte(address + 3) << 24;
        ramsyscall_printf("OBS spu-register-width %x: halves %x %x, word %x, bytes %x\n", address, low, high, both, bytes);
        cester_assert_uint_eq(0x1234 + 0x0101 * i, low);
        cester_assert_uint_eq(0x2b6d + 0x0101 * i, high);
        cester_assert_uint_eq(low | high << 16, both);
        cester_assert_uint_eq(low | high << 16, bytes);
    }
)
