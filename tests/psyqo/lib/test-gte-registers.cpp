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

#include "psyqo/gte-registers.hh"
#include "snitch_all.hpp"

using namespace psyqo;

TEST_CASE("GTE registers take any integer literal", "[gte-registers]") {
    GTE::write<GTE::Register::TRX>(0x1234);
    GTE::write<GTE::Register::TRX>(0);
    REQUIRE(GTE::readRaw<GTE::Register::TRX>() == 0u);
    GTE::write<GTE::Register::TRX>(-1);
    REQUIRE(GTE::readRaw<GTE::Register::TRX>() == 0xffffffffu);
    GTE::write<GTE::Register::TRX, GTE::Unsafe>(0u);
    REQUIRE(GTE::readRaw<GTE::Register::TRX>() == 0u);
    int32_t negative = -2;
    GTE::write<GTE::Register::TRX>(negative);
    REQUIRE(GTE::readRaw<GTE::Register::TRX>() == 0xfffffffeu);
    uint32_t value = 0x5678;
    GTE::write<GTE::Register::MAC0>(&value);
    REQUIRE(GTE::readRaw<GTE::Register::MAC0>() == 0x5678u);
}

TEST_CASE("the GTE's screen offset is in pixels", "[gte-registers]") {
    GTE::writeSafe<GTE::PseudoRegister::ScreenOffset>(Vec2{160.0, 120.5});
    REQUIRE(GTE::readRaw<GTE::Register::OFX>() == uint32_t(160 << 16));
    REQUIRE(GTE::readRaw<GTE::Register::OFY>() == uint32_t((120 << 16) + 0x8000));
    GTE::writeUnsafe<GTE::PseudoRegister::ScreenOffset>(Vec2{-160.0, 512.0});
    REQUIRE(GTE::readRaw<GTE::Register::OFX>() == uint32_t(-160 * 65536));
    REQUIRE(GTE::readRaw<GTE::Register::OFY>() == uint32_t(512 << 16));
}

namespace {

[[gnu::noinline]] uint32_t irgbToIR1(uint32_t color) {
    GTE::write<GTE::Register::IRGB, GTE::Safe>(color);
    return GTE::readRaw<GTE::Register::IR1>();
}

[[gnu::noinline]] uint32_t clearIrgbToIR1() {
    GTE::clear<GTE::Register::IRGB, GTE::Safe>();
    return GTE::readRaw<GTE::Register::IR1>();
}

// The number of nops between mtc2 to IRGB and mfc2 from IR1. The emulator does
// not model that delay, so the values alone would not show a missing one.
template <typename F>
unsigned nopsBetween(F* function) {
    const uint32_t* code = reinterpret_cast<const uint32_t*>(function);
    while ((*code & 0xffe0ffff) != 0x4880e000) code++;
    unsigned nops = 0;
    while (*++code == 0) nops++;
    return (*code & 0xffe0ffff) == 0x48004800 ? nops : 0;
}

}  // namespace

TEST_CASE("a safe IRGB write waits for IR1", "[gte-registers]") {
    REQUIRE(irgbToIR1(0) == 0u);
    REQUIRE(irgbToIR1(0x7fff) == 0xf80u);
    REQUIRE(clearIrgbToIR1() == 0u);
    REQUIRE(nopsBetween(irgbToIR1) >= 3u);
    REQUIRE(nopsBetween(clearIrgbToIR1) >= 3u);
}
