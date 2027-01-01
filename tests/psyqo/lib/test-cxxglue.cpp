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
#include <stddef.h>
#include <stdint.h>

#include "psyqo/kernel.hh"
#include "snitch_all.hpp"

// The memchr that common/crt0/cxxglue.c gives to C++ programs, by its symbol,
// so that neither a builtin nor an inline one from a header stands in for it.
extern "C" const void* glueMemchr(const void* s, int c, size_t n) __asm__("memchr");

TEST_CASE("memchr converts the character to unsigned char", "[cxxglue]") {
    const uint8_t b[4] = {'a', 0xff, 0xe9, 'a'};
    CHECK(glueMemchr(b, 'a', sizeof(b)) == b);
    CHECK(glueMemchr(b, 0xff, sizeof(b)) == b + 1);
    CHECK(glueMemchr(b, -1, sizeof(b)) == b + 1);
    CHECK(glueMemchr(b, static_cast<int8_t>(0xe9), sizeof(b)) == b + 2);
    CHECK(glueMemchr(b, 0x1ff, sizeof(b)) == b + 1);
    CHECK(glueMemchr(b, -1, 1) == nullptr);
    CHECK(glueMemchr(b, 'x', sizeof(b)) == nullptr);
}

extern "C" int __cxa_guard_acquire(uint32_t* guardObject);
extern "C" void __cxa_guard_release(uint32_t* guardObject);

// In an interrupt handler, COP0 Status has IEc clear and IM2 set. What comes back from the exception turns
// IEc on again, and nothing sets IM2.
TEST_CASE("the first use of a static object leaves the interrupts as they were", "[cxxglue]") {
    using namespace psyqo::Kernel::Internal;
    for (uint32_t enabled : {0x000, 0x001, 0x400, 0x401}) {
        uint32_t guard[2] = {0, 0};
        const uint32_t before = getCop0Status();
        const uint32_t status = (before & ~0x401) | enabled;
        setCop0Status(status);
        const int first = __cxa_guard_acquire(guard);
        const uint32_t afterFirst = getCop0Status();
        __cxa_guard_release(guard);
        setCop0Status(status);
        const int second = __cxa_guard_acquire(guard);
        const uint32_t afterSecond = getCop0Status();
        setCop0Status(before);
        CHECK(first == 1);
        CHECK(second == 0);
        CHECK(afterFirst == status);
        CHECK(afterSecond == status);
    }
}
