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

// Exceptions other than interrupts with the kernel taken over, where
// psyqo/src/vector.s dispatches them: a break has to reach the handler of its
// category with its own code, and anything else has to reach the crash handler
// with the exception code. Every category has a handler here, so a break sent
// to the wrong one is reported instead of stopping the program.
//
// The takeover wipes the first 4 kB of RAM, the vector of a resident debugger
// included, so there is no exit break to end on.

#include <stdarg.h>
#include <stdint.h>

#include "common/hardware/pcsxhw.h"
#include "common/syscalls/syscalls.h"
#include "common/util/encoder.hh"
#include "psyqo/application.hh"
#include "psyqo/gpu.hh"
#include "psyqo/kernel.hh"
#include "psyqo/scene.hh"
#include "psyqo/xprintf.h"

extern "C" uint32_t psyqoExceptionHandlerStop[];

namespace {

class TakeoverBreak final : public psyqo::Application {
    void prepare() override;
    void createScene() override;
};

class BreakScene final : public psyqo::Scene {
    void frame() override;
};

TakeoverBreak app;
BreakScene scene;

unsigned s_calls = 0;
unsigned s_category = 0;
uint32_t s_code = 0;
unsigned s_crashes = 0;
uint32_t s_exceptionCode = 0;

bool record(unsigned category, uint32_t code) {
    s_calls++;
    s_category = category;
    s_code = code;
    return true;
}

// Stands in for the crash handler, but comes back, past the instruction that
// trapped: vector.s returns to $k1.
void onCrash(uint32_t exceptionCode, uint32_t*) {
    s_crashes++;
    s_exceptionCode = exceptionCode;
    asm volatile("addiu $k1, $k1, 4");
}

void put(char c) {
    if (pcsx_present()) {
        pcsx_putc(c);
        return;
    }
    while ((*reinterpret_cast<volatile uint32_t*>(0xbf801054) & 1) == 0);
    *reinterpret_cast<volatile uint8_t*>(0xbf801050) = c;
}

void print(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vxprintf(
        [](const char* data, int size, void*) {
            for (int i = 0; i < size; i++) put(data[i]);
        },
        nullptr, fmt, args);
    va_end(args);
}

unsigned s_failures = 0;

void checkBreak(unsigned category, uint32_t code) {
    bool ok = (s_calls == 1) && (s_category == category) && (s_code == code);
    print("break %d, 0x%03x: %d calls, category %d, code 0x%03x: %s\n", category, code, s_calls, s_category, s_code,
          ok ? "ok" : "WRONG");
    if (!ok) s_failures++;
    s_calls = 0;
}

}  // namespace

void TakeoverBreak::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
    // Category 14 belongs to psyqo, which has a queue of handlers for it.
    psyqo::Kernel::queuePsyqoBreakHandler([](uint32_t code) { return record(14, code); });
    for (unsigned category = 0; category < 16; category++) {
        if (category == 14) continue;
        psyqo::Kernel::setBreakHandler(category, [category](uint32_t code) { return record(category, code); });
    }
    // What Kernel::installCrashHandler() writes there, for our own handler.
    uintptr_t handler = reinterpret_cast<uintptr_t>(onCrash);
    psyqoExceptionHandlerStop[0] = Mips::Encoder::lui(Mips::Encoder::Reg::V1, handler >> 16);
    psyqoExceptionHandlerStop[1] = Mips::Encoder::ori(Mips::Encoder::Reg::V1, handler & 0xffff);
    psyqo::Kernel::flushCache();
}

void TakeoverBreak::createScene() { pushScene(&scene); }

void BreakScene::frame() {
    asm volatile("break 14, 0x123" ::: "memory");
    checkBreak(14, 0x123);
    asm volatile("break 5, 0x3ff" ::: "memory");
    checkBreak(5, 0x3ff);
    asm volatile("break 1, 0" ::: "memory");
    checkBreak(1, 0);

    asm volatile("syscall 0" ::: "memory");
    bool ok = (s_crashes == 1) && (s_exceptionCode == 8);
    print("syscall: %d calls, exception code %d: %s\n", s_crashes, s_exceptionCode, ok ? "ok" : "WRONG");
    if (!ok) s_failures++;

    print(s_failures ? "takeover-break: FAIL\n" : "takeover-break: all checks passed\n");
    pcsx_exit(s_failures ? 1 : 0);
    while (1) asm("");
}

int main() {
    psyqo::Kernel::takeOverKernel();
    return app.run();
}
