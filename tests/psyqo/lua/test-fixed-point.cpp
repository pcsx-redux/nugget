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

// The FixedPoint type psyqo-lua gives Lua, each case a Lua expression run in
// a VM of its own and compared as text.

#include <EASTL/string.h>

#include "psyqo-lua/lua.hh"
#include "snitch_all.hpp"

namespace {

eastl::string eval(const char* expression) {
    psyqo::Lua L;
    eastl::string code = "local fp = FixedPoint.new\nlocal half = FixedPoint.newFromRaw(2048)\nreturn tostring(";
    code += expression;
    code += ")";
    const bool failed = L.loadBuffer(code.c_str(), code.size(), "case") != 0 || L.pcall(0, 1) != 0;
    const char* text = L.toString(-1);
    eastl::string result = failed ? "error" : text ? text : "nothing";
    L.close();
    return result;
}

}  // namespace

TEST_CASE("FixedPoint with a number on the right", "[Lua]") {
    REQUIRE(eval("fp(3) + 2") == "5");
    REQUIRE(eval("half - 1") == "-0.500");
    REQUIRE(eval("half * 3") == "1.500");
    REQUIRE(eval("fp(3) / 2") == "1.500");
    REQUIRE(eval("fp(3) < 4") == "true");
    REQUIRE(eval("fp(3) <= 2") == "false");
}

TEST_CASE("FixedPoint with a number on the left", "[Lua]") {
    REQUIRE(eval("2 + fp(3)") == "5");
    REQUIRE(eval("1 - half") == "0.500");
    REQUIRE(eval("3 * half") == "1.500");
    REQUIRE(eval("3 / fp(2)") == "1.500");
    REQUIRE(eval("1 / fp(0)") == "error");
    REQUIRE(eval("0 < half") == "true");
    REQUIRE(eval("1 < half") == "false");
    REQUIRE(eval("1 <= half") == "false");
    REQUIRE(eval("half > -1") == "true");
    REQUIRE(eval("-1 >= half") == "false");
}

TEST_CASE("FixedPoint with a FixedPoint", "[Lua]") {
    REQUIRE(eval("fp(3) + half") == "3.500");
    REQUIRE(eval("half - fp(3)") == "-2.500");
    REQUIRE(eval("half * half") == "0.250");
    REQUIRE(eval("fp(1) / half") == "2");
    REQUIRE(eval("half < fp(1)") == "true");
    REQUIRE(eval("half == FixedPoint.new(0, 2048)") == "true");
    REQUIRE(eval("-half") == "-0.500");
}

TEST_CASE("FixedPoint with anything else is an error", "[Lua]") {
    REQUIRE(eval("half + {}") == "error");
    REQUIRE(eval("{} + half") == "error");
    REQUIRE(eval("nil - half") == "error");
    REQUIRE(eval("{} * half") == "error");
    REQUIRE(eval("half / 'x'") == "error");
    REQUIRE(eval("{} < half") == "error");
}

TEST_CASE("FixedPoint methods on a value", "[Lua]") {
    REQUIRE(eval("half:raw()") == "2048");
    REQUIRE(eval("FixedPoint.raw(half)") == "2048");
    REQUIRE(eval("fp(7):toNumber()") == "7");
}

TEST_CASE("FixedPoint toNumber rounds to the nearest, halves up", "[Lua]") {
    REQUIRE(eval("FixedPoint.toNumber(half)") == "1");
    REQUIRE(eval("FixedPoint.toNumber(FixedPoint.newFromRaw(2047))") == "0");
    REQUIRE(eval("FixedPoint.toNumber(-half)") == "0");
    REQUIRE(eval("FixedPoint.toNumber(fp(-3))") == "-3");
    REQUIRE(eval("FixedPoint.toNumber(FixedPoint.newFromRaw(-3 * 4096 - 2049))") == "-4");
    REQUIRE(eval("FixedPoint.toNumber(FixedPoint.newFromRaw(2147483647))") == "524288");
}
