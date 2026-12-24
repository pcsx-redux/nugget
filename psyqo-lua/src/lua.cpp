/*

MIT License

Copyright (c) 2025 PCSX-Redux authors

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

#include "psyqo-lua/lua.hh"

#include <EASTL/string.h>

#include "psyqo/kernel.hh"
#include "psyqo/xprintf.h"

extern "C" {
int sprintf_for_Lua(char* buf, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int ret = vsprintf(buf, fmt, ap);
    va_end(ap);
    return ret;
}
}

static constexpr char PSYQO_FIXEDPOINT_METATABLE[] = "psyqo.FixedPoint";

// FixedPoint implementation

// The metatable is in the registry under its name, for other code, and under
// this address, which is found without hashing a string.
static const char s_fixedPointKey = 0;
static void pushFixedPointMetatable(psyqo::Lua& L) { L.rawGetP(LUA_REGISTRYINDEX, &s_fixedPointKey); }

void psyqo::Lua::push(FixedPoint<> fp) {
    createTable(0, 1);
    pushNumber(fp.raw());
    setField(-2, "_raw");
    pushFixedPointMetatable(*this);
    setMetatable(-2);
}

void psyqo::Lua::push(lua_CPPFunction f) {
    lua_pushlightuserdata(L, reinterpret_cast<void*>(f));
    lua_pushcclosure(
        L,
        [](lua_State* L) -> int {
            lua_CPPFunction f = reinterpret_cast<lua_CPPFunction>(lua_touserdata(L, lua_upvalueindex(1)));
            psyqo::Lua lua(L);
            return f(lua);
        },
        1);
}

// Check if value at index is a FixedPoint
bool psyqo::Lua::isFixedPoint(int idx) {
    if (!isTable(idx)) return false;

    // lua_getmetatable pushes nothing when the value has no metatable.
    if (!getMetatable(idx)) return false;
    pushFixedPointMetatable(*this);
    bool result = lua_rawequal(L, -1, -2);
    pop(2);  // Pop both metatables

    return result;
}

// The value of a table known to be a FixedPoint.
static psyqo::FixedPoint<> rawOf(psyqo::Lua& L, int idx) {
    L.getField(idx, "_raw");
    const int32_t raw = L.toNumber(-1);
    L.pop();
    return {raw, psyqo::FixedPoint<>::RAW};
}

// Get FixedPoint from stack at index idx
psyqo::FixedPoint<> psyqo::Lua::toFixedPoint(int idx) {
    if (!isFixedPoint(idx)) return {};
    return rawOf(*this, idx);
}

// Check and get FixedPoint (with error if not FixedPoint)
psyqo::FixedPoint<> psyqo::Lua::checkFixedPoint(int idx) {
    if (!isFixedPoint(idx)) {
        error("Expected FixedPoint, got %s", typeName(type(idx)));
        return {};
    }
    return rawOf(*this, idx);
}

// Optional FixedPoint (returns default if not present or nil)
psyqo::FixedPoint<> psyqo::Lua::optFixedPoint(int idx, FixedPoint<> def) {
    if (isNoneOrNil(idx)) return def;
    return checkFixedPoint(idx);
}

psyqo::Lua::Lua() : L(luaL_newstate()) {
    static_assert(sizeof(Lua) == sizeof(lua_State*));
    Kernel::assert(L, "Couldn't create Lua VM");
    luaL_openlibs(L);
    lua_atpanic(L, [](lua_State* L) -> int {
        const char* errorMsg = lua_tolstring(L, 1, nullptr);
        Kernel::abort(errorMsg);
    });
    setupFixedPointMetatable();
}

psyqo::Lua& psyqo::Lua::operator=(Lua&& oL) noexcept {
    if (this == &oL) return *this;

    Kernel::assert(!L, "Can't assign a Lua VM to another one.");

    L = oL.L;
    oL.L = nullptr;

    return *this;
}

void psyqo::Lua::close() {
    Kernel::assert(L, "Can't close an already closed VM");

    lua_close(L);
    L = nullptr;
}

lua_Number psyqo::Lua::toNumber(int idx, bool* isnum) {
    int success;
    lua_Number n = lua_tonumberx(L, idx, &success);
    if (isnum) *isnum = success;
    return n;
}

int psyqo::Lua::error(const char* fmt, ...) {
    va_list argp;
    va_start(argp, fmt);
    luaL_where(L, 1);
    lua_pushvfstring(L, fmt, argp);
    va_end(argp);
    lua_concat(L, 2);
    return lua_error(L);
}

void psyqo::Lua::pushf(const char* fmt, ...) {
    va_list argp;
    va_start(argp, fmt);
    lua_pushvfstring(L, fmt, argp);
    va_end(argp);
}

// A whole number and 1/4096ths, wrapping as the shifts of a script would.
static psyqo::FixedPoint<> fromParts(lua_Number integer, lua_Number fraction = 0) {
    return {int32_t((uint32_t(integer) << 12) + uint32_t(fraction)), psyqo::FixedPoint<>::RAW};
}

// An operand of an operator: a number or a FixedPoint.
static psyqo::FixedPoint<> operandOf(psyqo::Lua& L, int idx, const char* operation) {
    if (L.type(idx) == LUA_TNUMBER) return fromParts(L.toNumber(idx));
    if (!L.isFixedPoint(idx)) L.error("Cannot %s FixedPoint and %s", operation, L.typeName(L.type(idx)));
    return rawOf(L, idx);
}

void psyqo::Lua::setupFixedPointMetatable() {
    // Check if metatable already exists
    if (newMetatable(PSYQO_FIXEDPOINT_METATABLE) == 0) {
        // Metatable already exists, just pop it
        pop(1);
        return;
    }

    // The table of every FixedPoint function, the metatable of every FixedPoint,
    // and what scripts call FixedPoint. All of it is C++: a program linked
    // without the Lua parser has it too.
    copy(1);
    rawSetP(LUA_REGISTRYINDEX, &s_fixedPointKey);
    copy(1);
    setGlobal("FixedPoint");
    copy(1);
    setField(1, "__index");  // x:raw() and x:toNumber()

    push([](psyqo::Lua L) {
        // number * FixedPoint
        if (L.isNumber(1)) L.insert(1);
        if (!L.isFixedPoint(1)) {
            return L.error("Cannot multiply FixedPoint by this type");
        }

        // Get the first FixedPoint
        auto fp1 = rawOf(L, 1);

        if (L.isNumber(2)) {
            // FixedPoint * number
            lua_Number n = L.checkNumber(2);
            auto result = fp1 * n;
            L.push(result);
        } else if (L.isFixedPoint(2)) {
            // FixedPoint * FixedPoint
            auto fp2 = rawOf(L, 2);
            auto result = fp1 * fp2;
            L.push(result);
        } else {
            return L.error("Cannot multiply FixedPoint by this type");
        }

        return 1;
    });
    setField(1, "__mul");

    push([](psyqo::Lua L) {
        const bool isNumber1 = L.isNumber(1);
        if (!isNumber1 && !L.isFixedPoint(1)) {
            return L.error("Cannot divide FixedPoint by this type");
        }

        // The first operand, a number made a FixedPoint of
        auto fp1 = isNumber1 ? fromParts(L.checkNumber(1)) : rawOf(L, 1);

        if (L.isNumber(2)) {
            // FixedPoint / number
            lua_Number n = L.checkNumber(2);
            if (n == 0) return L.error("Division by zero");

            auto result = fp1 / n;
            L.push(result);
        } else if (L.isFixedPoint(2)) {
            // FixedPoint / FixedPoint
            auto fp2 = rawOf(L, 2);
            if (fp2.raw() == 0) return L.error("Division by zero");

            auto result = fp1 / fp2;
            L.push(result);
        } else {
            return L.error("Cannot divide FixedPoint by this type");
        }

        return 1;
    });
    setField(1, "__div");

    push([](psyqo::Lua L) {
        if (!L.isFixedPoint(1)) {
            return L.error("Expected FixedPoint table");
        }

        int32_t raw = rawOf(L, 1).raw();

        // Sign and magnitude, so that -0.5 prints as -0.500 rather than -1.500.
        // lua_pushfstring only knows %d, %s, %c, %f and %p, so the three
        // decimals go out as characters.
        bool negative = raw < 0;
        uint32_t magnitude = negative ? -uint32_t(raw) : uint32_t(raw);
        unsigned integer = magnitude >> 12;
        unsigned fraction = magnitude & 0xfff;

        if (fraction == 0) {
            L.pushf("%s%d", negative ? "-" : "", integer);
        } else {
            unsigned decimal = (fraction * 1000) >> 12;
            L.pushf("%s%d.%c%c%c", negative ? "-" : "", integer, '0' + decimal / 100, '0' + decimal / 10 % 10,
                    '0' + decimal % 10);
        }

        return 1;
    });
    setField(1, "__tostring");

    push([](psyqo::Lua L) {
        L.push(operandOf(L, 1, "add") + operandOf(L, 2, "add"));
        return 1;
    });
    setField(1, "__add");

    push([](psyqo::Lua L) {
        L.push(operandOf(L, 1, "subtract") - operandOf(L, 2, "subtract"));
        return 1;
    });
    setField(1, "__sub");

    push([](psyqo::Lua L) {
        L.push(-rawOf(L, 1));
        return 1;
    });
    setField(1, "__unm");

    // Lua only calls this for two tables.
    push([](psyqo::Lua L) {
        L.push(L.isFixedPoint(1) && L.isFixedPoint(2) && rawOf(L, 1) == rawOf(L, 2));
        return 1;
    });
    setField(1, "__eq");

    push([](psyqo::Lua L) {
        L.push(operandOf(L, 1, "compare") < operandOf(L, 2, "compare"));
        return 1;
    });
    setField(1, "__lt");

    push([](psyqo::Lua L) {
        L.push(operandOf(L, 1, "compare") <= operandOf(L, 2, "compare"));
        return 1;
    });
    setField(1, "__le");

    // FixedPoint.new(integer, fraction): the fraction is in 1/4096ths.
    push([](psyqo::Lua L) {
        L.push(fromParts(L.checkNumber(1), L.optNumber(2, 0)));
        return 1;
    });
    setField(1, "new");

    push([](psyqo::Lua L) {
        L.push(FixedPoint<>(int32_t(L.checkNumber(1)), FixedPoint<>::RAW));
        return 1;
    });
    setField(1, "newFromRaw");

    push([](psyqo::Lua L) {
        L.pushNumber(L.checkFixedPoint(1).raw());
        return 1;
    });
    setField(1, "raw");

    // The nearest whole number. The half is added after the shift, so the
    // largest values do not wrap.
    push([](psyqo::Lua L) {
        const int32_t raw = L.checkFixedPoint(1).raw();
        L.pushNumber((raw >> 12) + ((raw >> 11) & 1));
        return 1;
    });
    setField(1, "toNumber");

    pop();
}

int psyqo::Lua::pcall(int nargs, int nresults) {
    int n = getTop();
    int errorfunc = n - nargs;
    lua_pushcfunction(L, traceback);
    insert(errorfunc);
    int r = lua_pcall(L, nargs, nresults, errorfunc);
    remove(errorfunc);
    return r;
}

int psyqo::Lua::traceback(lua_State* L) {
    int n = lua_gettop(L);
    const char* msgPtr = n >= 1 ? lua_tostring(L, 1) : nullptr;
    eastl::string msg = msgPtr ? msgPtr : "no message";
    lua_settop(L, 0);
    luaL_traceback(L, L, msg.c_str(), 1);
    return 1;
}
