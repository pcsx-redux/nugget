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

#include <type_traits>

#include "psyqo/hardware/cdrom.hh"
#include "psyqo/hardware/cpu.hh"
#include "psyqo/hardware/gpu.hh"
#include "psyqo/kernel.hh"
#include "snitch_all.hpp"

using namespace psyqo;
using namespace psyqo::Hardware;

TEST_CASE("IMask can be saved and restored", "[hwregs]") {
    static_assert(std::is_assignable_v<CPU::IRQReg<0x0070>&, uint32_t>);
    static_assert(std::is_assignable_v<CPU::IRQReg<0x0074>&, uint32_t>);
    Kernel::fastEnterCriticalSection();
    uint32_t saved = CPU::IMask;
    CPU::IMask = uint32_t(8);
    uint32_t written = CPU::IMask;
    CPU::IMask = saved;
    uint32_t restored = CPU::IMask;
    Kernel::fastLeaveCriticalSection();
    REQUIRE((written & 0x7ff) == 8u);
    // The upper half is not driven on a console.
    REQUIRE((restored & 0x7ff) == (saved & 0x7ff));
}

TEST_CASE("hardware register index counts registers", "[hwregs]") {
    using Words = BasicAccess<0x0810, 0x1f801000, uint32_t>;
    using Halfwords = BasicAccess<0x0c00, 0x1f801000, uint16_t>;
    using Bytes = BasicAccess<0x0800, 0x1f801000, uint8_t>;
    REQUIRE(reinterpret_cast<uintptr_t>(Words::accessPtr(0)) == 0x1f801810u);
    REQUIRE(reinterpret_cast<uintptr_t>(Words::accessPtr(1)) == 0x1f801814u);
    REQUIRE(reinterpret_cast<uintptr_t>(&Words::access(1)) == 0x1f801814u);
    REQUIRE(reinterpret_cast<uintptr_t>(Halfwords::accessPtr(3)) == 0x1f801c06u);
    REQUIRE(reinterpret_cast<uintptr_t>(&Halfwords::access(3)) == 0x1f801c06u);
    REQUIRE(reinterpret_cast<uintptr_t>(Bytes::accessPtr(3)) == 0x1f801803u);
}

TEST_CASE("throwAway works on the banked CD registers", "[hwregs]") {
    CDRom::Cause.throwAway();
    REQUIRE((uint8_t(CDRom::Ctrl) & 3) == 1);
    CDRom::DataRequest.throwAway();
    REQUIRE((uint8_t(CDRom::Ctrl) & 3) == 0);
}
