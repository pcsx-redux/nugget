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

#include "common/hardware/pcsxcmd.h"
#include "common/hardware/pcsxhw.h"
#include "common/syscalls/syscalls.h"
#include "snitch_all.hpp"

static void psyqo_console_print(std::string_view message) noexcept {
    for (char c : message) {
        syscall_putchar(c);
    }
}

// replace with actual pcdrv later
static void pcdrv_file_open(snitch::file_object_storage& storage, std::string_view filename) {
    int fd = 0;  // PCopen(...);
    storage.emplace<int>(fd);
}

static void pcdrv_file_write(const snitch::file_object_storage& storage, std::string_view message) noexcept {
    int fd = storage.get_mutable<int>();
    // PCwrite(fd, message.data(), message.size());
    pcsx_reportWrite(message.data(), message.size());
}

static void pcdrv_file_close(snitch::file_object_storage& storage) noexcept {
    int fd = storage.get_mutable<int>();
    // PCclose(fd);
    storage.reset();
}

int main() {
    snitch::cli::console_print = &psyqo_console_print;
    snitch::tests.print_callback = &psyqo_console_print;
    snitch::io::file_open = pcdrv_file_open;
    snitch::io::file_write = pcdrv_file_write;
    snitch::io::file_close = pcdrv_file_close;

    const char* argsForReporting[] = {"psyqo", "--reporter", "xml", "--out", "results.xml"};
    int argcForReporting = static_cast<int>(sizeof(argsForReporting) / sizeof(argsForReporting[0]));
    const char* args[] = {"psyqo"};
    int argc = static_cast<int>(sizeof(args) / sizeof(args[0]));
    // replace with reading CLI args later
    bool reporting = pcsx_present() && pcsx_reportWrite(NULL, 0);

    const auto input =
        snitch::cli::parse_arguments(reporting ? argcForReporting : argc, reporting ? argsForReporting : args);

    snitch::tests.configure(*input);
    bool success = snitch::tests.run_tests(*input);

    if (success) {
        ramsyscall_printf("All tests passed!\n");
    } else {
        ramsyscall_printf("Some tests FAILED!\n");
    }

    // Signal to the emulator via exit code.
    pcsx_exit(success ? 0 : 1);
    return success ? 0 : 1;
}
