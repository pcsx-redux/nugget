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

TEST_CASE("FixedPoint.new takes a whole number and 1/4096ths", "[Lua]") {
    REQUIRE(eval("fp(1, 1024)") == "1.250");
    REQUIRE(eval("fp(-1, 1024)") == "-0.750");
    REQUIRE(eval("fp(1, nil)") == "1");
    REQUIRE(eval("fp()") == "error");
    REQUIRE(eval("fp(half)") == "error");
}

TEST_CASE("FixedPoint equality", "[Lua]") {
    REQUIRE(eval("half == {}") == "false");
    REQUIRE(eval("half == 0") == "false");
    REQUIRE(eval("half ~= fp(1)") == "true");
    REQUIRE(eval("half == setmetatable({}, {__eq = function() return true end})") == "false");
}

TEST_CASE("FixedPoint errors name the operation and the other type", "[Lua]") {
    REQUIRE(eval("select(2, pcall(function() return half + {} end))") ==
            "[string \"case\"]:3: Cannot add FixedPoint and table");
    REQUIRE(eval("select(2, pcall(function() return nil - half end))") ==
            "[string \"case\"]:3: Cannot subtract FixedPoint and nil");
    REQUIRE(eval("select(2, pcall(function() return half <= {} end))") ==
            "[string \"case\"]:3: Cannot compare FixedPoint and table");
    REQUIRE(eval("select(2, pcall(FixedPoint.raw, 1))") == "Expected FixedPoint, got number");
}

TEST_CASE("FixedPoint between C++ and Lua", "[Lua]") {
    psyqo::Lua L;
    L.push(psyqo::FixedPoint<>(-6144, psyqo::FixedPoint<>::RAW));
    REQUIRE(L.getTop() == 1);
    REQUIRE(L.isFixedPoint(1));
    REQUIRE(L.toFixedPoint(1).raw() == -6144);
    L.setGlobal("x");
    REQUIRE(L.loadBuffer("return x * 2, x:raw(), {_raw = 1}") == 0);
    REQUIRE(L.pcall(0, 3) == 0);
    REQUIRE(L.toFixedPoint(1).raw() == -12288);
    REQUIRE(L.toNumber(2) == -6144);
    REQUIRE(!L.isFixedPoint(3));
    L.close();
}

TEST_CASE("FixedPoint is a value", "[Lua]") {
    REQUIRE(eval("half._raw") == "2048");
    REQUIRE(eval("(-half)._raw") == "-2048");
    REQUIRE(eval("half.nothing") == "nil");
    REQUIRE(eval("(function() local s = '' for k, v in pairs(half) do s = s .. k .. v end return s end)()") ==
            "_raw2048");
    REQUIRE(eval("type(half)") == "table");
    REQUIRE(eval("type(newproxy)") == "nil");
    REQUIRE(eval("select('#', type(half))") == "1");
    REQUIRE(eval("({[half] = 'x'})[fp(0, 2048)]") == "x");
    REQUIRE(eval("({[half] = 'x'})[2048]") == "nil");
    REQUIRE(eval("rawequal(half, fp(0, 2048))") == "true");
    REQUIRE(eval("select(2, pcall(function() half._raw = 1 end))") ==
            "[string \"case\"]:3: A FixedPoint is a value: assign a new one, FixedPoint.newFromRaw(n)");
}

TEST_CASE("FixedPoint sums wrap", "[Lua]") {
    REQUIRE(eval("(FixedPoint.newFromRaw(2147483647) + FixedPoint.newFromRaw(1))._raw") == "-2147483648");
    REQUIRE(eval("(FixedPoint.newFromRaw(-2147483647) - FixedPoint.newFromRaw(2))._raw") == "2147483647");
    REQUIRE(eval("FixedPoint.newFromRaw(-1) < FixedPoint.newFromRaw(0)") == "true");
    REQUIRE(eval("FixedPoint.newFromRaw(1) <= FixedPoint.newFromRaw(1)") == "true");
}

TEST_CASE("FixedPoint makes no garbage", "[Lua]") {
    psyqo::Lua L;
    REQUIRE(L.loadBuffer("local a, b = FixedPoint.new(3), FixedPoint.new(1)\n"
                         "return function() for i = 1, 200 do a = (a + b - b) * 1 / 1 end return a end") == 0);
    REQUIRE(L.pcall(0, 1) == 0);
    L.gc(LUA_GCCOLLECT, 0);
    L.gc(LUA_GCSTOP, 0);
    L.copy(1);
    REQUIRE(L.pcall(0, 0) == 0);  // the first run makes room for its calls
    const int before = L.gc(LUA_GCCOUNT, 0) * 1024 + L.gc(LUA_GCCOUNTB, 0);
    REQUIRE(L.pcall(0, 1) == 0);
    REQUIRE(L.gc(LUA_GCCOUNT, 0) * 1024 + L.gc(LUA_GCCOUNTB, 0) == before);
    REQUIRE(L.toFixedPoint(-1).raw() == 3 * 4096);
    L.close();
}

TEST_CASE("A light userdata is no FixedPoint", "[Lua]") {
    psyqo::Lua L;
    L.push(static_cast<void*>(&L));
    REQUIRE(!L.isFixedPoint(1));
    REQUIRE(L.toFixedPoint(1).raw() == 0);
    REQUIRE(L.toUserdata(1) == &L);
    REQUIRE(L.isLightUserdata(1));
    REQUIRE(L.getMetatable(1) == 0);
    L.push(psyqo::FixedPoint<>(int32_t(uintptr_t(&L)), psyqo::FixedPoint<>::RAW));
    REQUIRE(L.toUserdata(2) == nullptr);
    REQUIRE(!L.isLightUserdata(2));
    REQUIRE(!L.isTable(2));
    REQUIRE(!lua_rawequal(L.getState(), 1, 2));
    L.close();
}

// Lua finds the name of a field by the address of the C string.
TEST_CASE("Field names in a buffer which changes", "[Lua]") {
    psyqo::Lua L;
    alignas(4) char name[4] = "a0";
    L.newTable();
    for (int round = 0; round < 3; round++) {
        for (int i = 0; i < 10; i++) {
            name[1] = '0' + i;
            L.pushNumber(round * 10 + i);
            L.setField(1, name);
        }
        L.gc(LUA_GCCOLLECT, 0);
    }
    for (int i = 0; i < 10; i++) {
        name[1] = '0' + i;
        L.getField(1, name);
        REQUIRE(L.toNumber(-1) == 20 + i);
        L.pop();
    }
    // A name nothing else holds, collected and asked for again.
    name[0] = 'z';
    for (int i = 0; i < 50; i++) {
        L.getField(1, name);
        REQUIRE(L.isNil(-1));
        L.pop();
        L.gc(LUA_GCSTEP, 0);
    }
    name[1] = 0;
    L.getField(1, name);
    REQUIRE(L.isNil(-1));
    L.close();
}

TEST_CASE("Numerals with a point", "[Lua]") {
    using namespace psyqo::fixed_point_literals;
    // Rounded as the _fp literals of C++ are.
    REQUIRE(eval("(1.1)._raw") == "4506");
    REQUIRE((1.1_fp).raw() == 4506);
    REQUIRE(eval("(-1.1)._raw") == "-4506");
    REQUIRE((-1.1_fp).raw() == -4506);
    REQUIRE(eval("({1.0, .5, 1., 0.0, -0.0, 524287.9998})[1]") == "1");
    REQUIRE(eval(".5 == half and 1. == fp(1) and 0.0 == fp(0) and -0.0 == fp(0)") == "true");
    REQUIRE(eval("(524287.9998)._raw") == "2147483647");
    REQUIRE(eval("half + 1.1") == "1.600");
    REQUIRE(eval("1 + 1.5") == "2.500");
    REQUIRE(eval("1.5 * 1.5") == "2.250");
    REQUIRE(eval("half < 0.75") == "true");
    REQUIRE(eval("1.0 == 1") == "false");
    REQUIRE(eval("1.0 == 4096") == "false");
    REQUIRE(eval("- - 1.5") == "1.500");
    REQUIRE(eval("(1.5):raw()") == "6144");
    REQUIRE(eval("not 0.0") == "false");
    REQUIRE(eval("0.0 and 'yes' or 'no'") == "yes");
    REQUIRE(eval("nil or 2.5") == "2.500");
    REQUIRE(eval("({[1.5] = 'x', [1] = 'y'})[1.5]") == "x");
    REQUIRE(eval("1 ..2") == "12");
    REQUIRE(eval("#{1.5, 2.5, n = 3.5}") == "2");
}

TEST_CASE("Numerals which are none", "[Lua]") {
    for (const char* numeral : {"524288.0", "524287.9999", "1.2.3", "1..2", "1.5e3", "0x1.8"}) {
        psyqo::Lua L;
        eastl::string code = "return ";
        code += numeral;
        REQUIRE(L.loadBuffer(code.c_str(), code.size(), "case") != 0);
        eastl::string message = L.toString(-1);
        REQUIRE(message.find("malformed number near '") != eastl::string::npos);
        L.close();
    }
}

// More constants than an instruction can name by itself, and one of each value.
TEST_CASE("Many numerals with a point", "[Lua]") {
    psyqo::Lua L;
    eastl::string code = "local s = 0.0\n";
    for (int i = 0; i < 300; i++) {
        code += "s = s + ";
        code += char('0' + i / 100);
        code += char('0' + i / 10 % 10);
        code += char('0' + i % 10);
        code += ".5\n";
    }
    code += "return s, -s, -299.5";
    REQUIRE(L.loadBuffer(code.c_str(), code.size(), "case") == 0);
    REQUIRE(L.pcall(0, 3) == 0);
    REQUIRE(L.toFixedPoint(1).raw() == 45000 * 4096);
    REQUIRE(L.toFixedPoint(2).raw() == -45000 * 4096);
    REQUIRE(L.toFixedPoint(3).raw() == -299 * 4096 - 2048);
    L.close();
}

TEST_CASE("Numerals with a point in bytecode", "[Lua]") {
    eastl::string bytecode;
    {
        psyqo::Lua L;
        constexpr eastl::string_view code = "return 1.1, -2.5, 3, 'x', 0.0";
        REQUIRE(L.loadBuffer(code.data(), code.size(), "case") == 0);
        auto writer = [](lua_State*, const void* p, size_t size, void* out) {
            static_cast<eastl::string*>(out)->append(static_cast<const char*>(p), size);
            return 0;
        };
        REQUIRE(lua_dump(L.getState(), writer, &bytecode) == 0);
        L.close();
    }
    psyqo::Lua L;
    REQUIRE(L.loadBuffer(bytecode.data(), bytecode.size(), "case") == 0);
    REQUIRE(L.pcall(0, 5) == 0);
    REQUIRE(L.toFixedPoint(1).raw() == 4506);
    REQUIRE(L.toFixedPoint(2).raw() == -10240);
    REQUIRE(L.toNumber(3) == 3);
    REQUIRE(eastl::string(L.toString(4)) == "x");
    REQUIRE(L.isFixedPoint(5));
    REQUIRE(L.toFixedPoint(5).raw() == 0);
    L.close();
}

// Lua does most operators itself. The metamethods are psyqo's arithmetic.
TEST_CASE("FixedPoint operators and their metamethods", "[Lua]") {
    psyqo::Lua L;
    constexpr eastl::string_view code = R"(
        local raw = FixedPoint.newFromRaw
        local values = {
            0, 1, -1, 2, -3, 7, 4095, 4096, 524287, -524288, 524288, 2147483647, -2147483647 - 1,
            raw(0), raw(1), raw(-1), raw(4095), raw(-4095), 1.0, -1.0, 1.1, -2.7, 0.0002, 700.25, -45000.5,
            raw(2147483647), raw(-2147483647), raw(-2147483647 - 1),
        }
        local ops = {
            add = function(a, b) return a + b end, sub = function(a, b) return a - b end,
            mul = function(a, b) return a * b end, div = function(a, b) return a / b end,
            lt = function(a, b) return a < b end, le = function(a, b) return a <= b end,
        }
        local count = 0
        for name, op in pairs(ops) do
            local meta = FixedPoint["__" .. name]
            for _, a in ipairs(values) do
                for _, b in ipairs(values) do
                    if type(a) == "table" or type(b) == "table" then
                        local ok, x = pcall(op, a, b)
                        local ok2, y = pcall(meta, a, b)
                        if ok ~= ok2 or ok and x ~= y then
                            error(name .. " " .. tostring(a) .. " " .. tostring(b) .. ": " .. tostring(x) .. ", " .. tostring(y))
                        end
                        if ok then count = count + 1 end
                    end
                end
            end
        end
        return count)";
    REQUIRE(L.loadBuffer(code.data(), code.size(), "case") == 0);
    const bool failed = L.pcall(0, 1) != 0;
    if (failed) FAIL(L.toString(-1));
    REQUIRE(L.toNumber(-1) == 3647);  // all but the divisions by zero
    L.close();
}

TEST_CASE("Where a FixedPoint can't go", "[Lua]") {
    REQUIRE(eval("tonumber('1.1')") == "nil");
    REQUIRE(eval("select(2, pcall(function() for i = 0.5, 2 do end end))") ==
            "[string \"case\"]:3: 'for' initial value must be a number");
    REQUIRE(eval("select(2, pcall(function() return 1.5 / 0 end))") == "[string \"case\"]:3: Division by zero");
    REQUIRE(eval("select(2, pcall(function() return 1.5 % 1 end))") ==
            "[string \"case\"]:3: attempt to perform arithmetic on a userdata value");
}

// Compared with a constant, which the VM names in another way than a register.
TEST_CASE("Comparisons whose metamethod yields", "[Lua]") {
    psyqo::Lua L;
    constexpr eastl::string_view code = R"(
        local calls = ""
        local function meta(name, f)
            return function(a, b)
                calls = calls .. name
                coroutine.yield()
                return f(type(a) == "table" and a.n or a, type(b) == "table" and b.n or b)
            end
        end
        local lt = meta("lt ", function(a, b) return a < b end)
        local le = meta("le ", function(a, b) return a <= b end)
        local both = setmetatable({n = 2}, {__lt = lt, __le = le})
        local onlylt = setmetatable({n = 2}, {__lt = lt})
        local results = ""
        local function check(f)
            local co = coroutine.wrap(function() return f() and "yes " or "no " end)
            results = results .. (co() or co())
        end
        for _, x in ipairs {both, onlylt} do
            check(function() return x >= 1 end)
            check(function() return x >= 2 end)
            check(function() return x >= 3 end)
            check(function() return x <= 1 end)
            check(function() return x <= 2 end)
            check(function() return x <= 3 end)
            check(function() return x > 1 end)
            check(function() return x < 1 end)
        end
        return results, calls)";
    REQUIRE(L.loadBuffer(code.data(), code.size(), "case") == 0);
    if (L.pcall(0, 2) != 0) FAIL(L.toString(-1));
    REQUIRE(eastl::string(L.toString(1)) == "yes yes no no yes yes yes no yes yes no no yes yes yes no ");
    REQUIRE(eastl::string(L.toString(2)) == "le le le le le le lt lt lt lt lt lt lt lt lt lt ");
    L.close();
}
