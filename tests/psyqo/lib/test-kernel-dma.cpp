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

#include "common/psxlibc/setjmp.h"
#include "common/syscalls/syscalls.h"
#include "psyqo/kernel.hh"
#include "snitch_all.hpp"

using namespace psyqo;

namespace {

JmpBuf s_jmpbuf;
void leaveAbort() { syscall_longjmp(&s_jmpbuf, 1); }

// Whether f() ends in Kernel::abort(). That prints before it stops, so the A0
// table entry of printf brings us back.
template <typename F>
[[gnu::noinline]] bool aborts(F&& f) {
    void (*volatile & print)() = *reinterpret_cast<void (*volatile*)()>(0x200 + 0x3f * 4);
    static void (*s_saved)();
    s_saved = print;
    if (syscall_setjmp(&s_jmpbuf)) {
        print = s_saved;
        Kernel::fastLeaveCriticalSection();
        return true;
    }
    print = leaveAbort;
    f();
    print = s_saved;
    return false;
}

}  // namespace

TEST_CASE("a DMA channel takes four callbacks", "[dma-events]") {
    // DMA5 is not used by psyqo, and DMA6 is the channel after it.
    static unsigned s_slots[4];
    static unsigned s_fifth;
    for (auto& slot : s_slots) slot = Kernel::registerDmaEvent(Kernel::DMA::EXP1, []() {});
    s_fifth = 0;
    bool refused = aborts([]() { s_fifth = Kernel::registerDmaEvent(Kernel::DMA::EXP1, []() {}); });
    if (!refused) Kernel::unregisterDmaEvent(s_fifth);
    for (auto slot : s_slots) Kernel::unregisterDmaEvent(slot);
    REQUIRE(refused);
}

TEST_CASE("unregisterDmaEvent refuses a slot past the channel's last", "[dma-events]") {
    // The slot after it is the first of the next channel. This takes that one, unless the GPU has it.
    unsigned next = Kernel::registerDmaEvent(Kernel::DMA::OTC, []() {});
    bool refused = aborts([]() { Kernel::unregisterDmaEvent((unsigned(Kernel::DMA::EXP1) << 16) | 4); });
    if (refused || (next & 0xffff)) Kernel::unregisterDmaEvent(next);
    REQUIRE(refused);
}
