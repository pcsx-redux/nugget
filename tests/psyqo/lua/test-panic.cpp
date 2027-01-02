/*

MIT License

Copyright (c) 2027 PCSX-Redux authors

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

// An error outside of any pcall ends the program, and says which one it was.

#include <EASTL/string.h>

#include "../lib/aborts.hh"
#include "psyqo-lua/lua.hh"
#include "snitch_all.hpp"

namespace {

eastl::string s_abortMessage;

// What Kernel::abort() prints with.
void readAbort(const char*, const char*, int, const char* message) {
    s_abortMessage = message ? message : "no message";
    leaveAbort();
}

template <typename F>
[[gnu::noinline]] eastl::string abortMessage(F&& raise) {
    void (*volatile & print)(const char*, const char*, int, const char*) =
        *reinterpret_cast<void (*volatile*)(const char*, const char*, int, const char*)>(0x200 + 0x3f * 4);
    static void (*s_saved)(const char*, const char*, int, const char*);
    s_saved = print;
    s_abortMessage = "no abort";
    if (!syscall_setjmp(&s_jmpbuf)) {
        print = readAbort;
        psyqo::Lua L;
        raise(L);
    }
    print = s_saved;
    psyqo::Kernel::fastLeaveCriticalSection();
    return s_abortMessage;
}

}  // namespace

TEST_CASE("An error without anything else on the stack", "[Lua]") {
    REQUIRE(abortMessage([](psyqo::Lua& L) { L.error("broken"); }) == "broken");
}

TEST_CASE("An error above something else on the stack", "[Lua]") {
    REQUIRE(abortMessage([](psyqo::Lua& L) {
                L.push("an argument");
                L.error("broken");
            }) == "broken");
    REQUIRE(abortMessage([](psyqo::Lua& L) {
                L.newTable();
                L.error("broken");
            }) == "broken");
}

TEST_CASE("An error that isn't a text", "[Lua]") {
    REQUIRE(abortMessage([](psyqo::Lua& L) {
                L.newTable();
                lua_error(L.getState());
            }) == "Lua error without a message");
}
