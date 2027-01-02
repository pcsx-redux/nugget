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

#include "psyqo/host-link.hh"
#include "snitch_all.hpp"

// The two registers of the chip, in RAM.
TEST_CASE("the FT232H driver polls the status register", "[host-link]") {
    static volatile uint8_t s_registers[2];
    auto address = [](unsigned i) { return uint32_t(reinterpret_cast<uintptr_t>(&s_registers[i])); };
    for (bool activeLow : {false, true}) {
        const uint8_t none = activeLow ? 0xff : 0xfc;
        s_registers[1] = none;
        psyqo::installFT232HDriver({.data = address(0), .status = address(1), .activeLow = activeLow});
        const auto* driver = psyqo::HostLink::get();
        REQUIRE(!driver->hasData());
        REQUIRE(!driver->hasRoom());
        s_registers[1] = none ^ 1;
        REQUIRE(driver->hasData());
        REQUIRE(!driver->hasRoom());
        s_registers[0] = 0x5a;
        REQUIRE(driver->get() == uint8_t(0x5a));
        s_registers[1] = none ^ 2;
        REQUIRE(!driver->hasData());
        REQUIRE(driver->hasRoom());
        driver->put(0xa5);
        REQUIRE(s_registers[0] == uint8_t(0xa5));
    }
}
