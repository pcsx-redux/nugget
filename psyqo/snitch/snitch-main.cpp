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

// The main of every program built with psyqo/snitch.mk. Being in a library, it
// is only linked into programs that do not define their own.

#include "common/hardware/pcsxcmd.h"
#include "common/hardware/pcsxhw.h"
#include "common/kernel/pcdrv.h"
#include "common/syscalls/syscalls.h"
#include "snitch_all.hpp"

extern "C" const char snitch_suite_name[];

namespace {

void consolePrint(std::string_view message) noexcept {
    for (char c : message) syscall_putchar(c);
}

// The report file of --out, on the PCDRV host.
void reportOpen(snitch::file_object_storage& storage, std::string_view filename) {
    char name[256];
    int fd = -1;
    if (filename.size() < sizeof(name)) {
        filename.copy(name, filename.size());
        name[filename.size()] = 0;
        fd = PCcreat(name, 0);
    }
    if (fd < 0) consolePrint("Cannot create the report file\n");
    storage.emplace<int>(fd);
}

void reportWrite(const snitch::file_object_storage& storage, std::string_view message) noexcept {
    int fd = storage.get<int>();
    if (fd >= 0) PCwrite(fd, message.data(), message.size());
}

void reportClose(snitch::file_object_storage& storage) noexcept {
    int fd = storage.get<int>();
    if (fd >= 0) PCclose(fd);
    storage.reset();
}

// Without arguments, the report the emulator collects. It picks the name, so
// there is no handle to keep.
void collectOpen(snitch::file_object_storage& storage, std::string_view filename) { storage.emplace<int>(0); }

void collectWrite(const snitch::file_object_storage& storage, std::string_view message) noexcept {
    pcsx_reportWrite(message.data(), message.size());
}

void collectClose(snitch::file_object_storage& storage) noexcept { storage.reset(); }

// pcsx_exit does nothing on a console, where the break halts into the resident
// debugger with the code in $a0.
[[noreturn]] void finish(int code) {
    pcsx_exit(code);
    PCexitBreak(code);
    while (1) asm("");
}

}  // namespace

int main(int argc, char** argv) {
    snitch::cli::console_print = &consolePrint;
    snitch::tests.print_callback = &consolePrint;
    snitch::io::file_open = &reportOpen;
    snitch::io::file_write = &reportWrite;
    snitch::io::file_close = &reportClose;

    // The host's arguments are snitch's. Without any, write a report when the
    // emulator collects one.
    argv[0] = const_cast<char*>(snitch_suite_name);
    const char* reporting[] = {snitch_suite_name, "--reporter", "xml", "--out", "results.xml"};
    const char* const* args = argv;
    if ((argc <= 1) && pcsx_present() && pcsx_reportWrite(NULL, 0)) {
        argc = sizeof(reporting) / sizeof(reporting[0]);
        args = reporting;
        snitch::io::file_open = &collectOpen;
        snitch::io::file_write = &collectWrite;
        snitch::io::file_close = &collectClose;
    }

    const auto input = snitch::cli::parse_arguments(argc, args);
    if (!input) finish(1);

    snitch::tests.configure(*input);
    bool success = snitch::tests.run_tests(*input);

    ramsyscall_printf(success ? "All tests passed!\n" : "Some tests FAILED!\n");
    finish(success ? 0 : 1);
}
