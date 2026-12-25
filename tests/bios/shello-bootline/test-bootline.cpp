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

#include <EASTL/string_view.h>

#include "shello/bootline.hh"
#include "snitch_all.hpp"

// What the shell takes from SYSTEM.CNF before it decides that the program is
// missing. Calling a disc broken when the BIOS would have started it is the
// mistake that matters here, so everything unusual has to come out as UNKNOWN.

using shello::BootLine;

namespace {

struct Parsed {
    BootLine result;
    char path[64];
};

template <size_t N>
Parsed parse(const char (&cnf)[N]) {
    Parsed ret = {};
    ret.result = shello::parseBootLine(cnf, N - 1, ret.path, sizeof(ret.path));
    return ret;
}

bool found(const Parsed& parsed, eastl::string_view path) {
    return (parsed.result == BootLine::FOUND) && (path == parsed.path);
}

}  // namespace

TEST_CASE("the usual SYSTEM.CNF", "[bootline]") {
    CHECK(
        found(parse("BOOT = cdrom:\\SLUS_000.01;1\r\nTCB = 4\r\nEVENT = 10\r\nSTACK = 801FFFF0\r\n"), "SLUS_000.01;1"));
    CHECK(found(parse("BOOT=cdrom:SLUS_000.01;1\r\n"), "SLUS_000.01;1"));
    CHECK(found(parse("TCB = 4\r\nEVENT = 10\r\nBOOT = cdrom:\\SLUS_000.01;1"), "SLUS_000.01;1"));
}

TEST_CASE("variations on the path", "[bootline]") {
    CHECK(found(parse("BOOT = cdrom:\\EXE\\MAIN.EXE;1\r\n"), "EXE/MAIN.EXE;1"));
    CHECK(found(parse("BOOT = cdrom:\\\\MAIN.EXE;1\r\n"), "MAIN.EXE;1"));
    CHECK(found(parse("BOOT = cdrom0:\\MAIN.EXE;1\r\n"), "MAIN.EXE;1"));
    CHECK(found(parse("BOOT = cdrom:\\main.exe\r\n"), "MAIN.EXE;1"));
    CHECK(found(parse("BOOT = cdrom:\\MAIN.EXE;1 some arguments\r\n"), "MAIN.EXE;1"));
    CHECK(found(parse("BOOT = cdrom:\\MAIN.EXE;1\targuments\r\n"), "MAIN.EXE;1"));
    CHECK(found(parse("BOOT\t=\tcdrom:\\MAIN.EXE;1\n"), "MAIN.EXE;1"));
}

TEST_CASE("nothing to start", "[bootline]") {
    CHECK(parse("").result == BootLine::MISSING);
    CHECK(parse("TCB = 4\r\nEVENT = 10\r\n").result == BootLine::MISSING);
    CHECK(parse("BOOT").result == BootLine::MISSING);
    CHECK(parse("BOOT =").result == BootLine::MISSING);
    CHECK(parse("BOOT = cdrom:").result == BootLine::MISSING);
    CHECK(parse("BOOT = cdrom:\\\r\nTCB = 4\r\n").result == BootLine::MISSING);
    CHECK(parse("BOO").result == BootLine::MISSING);
    CHECK(parse("REBOOT = cdrom:\\MAIN.EXE;1\r\n").result == BootLine::MISSING);
}

TEST_CASE("left for the BIOS to try", "[bootline]") {
    CHECK(parse("BOOT = bu00:SAVE\r\n").result == BootLine::UNKNOWN);
    CHECK(parse("BOOT = MAIN.EXE;1\r\n").result == BootLine::UNKNOWN);
    CHECK(parse("BOOT = cdrom:\\SLUS_???.??;1\r\n").result == BootLine::UNKNOWN);
    CHECK(
        parse("BOOT = cdrom:\\AN_EXTREMELY_LONG_DIRECTORY_NAME\\AND_ANOTHER_LONG_DIRECTORY_NAME\\X.EXE;1\r\n").result ==
        BootLine::UNKNOWN);
}

TEST_CASE("stays inside of the file", "[bootline]") {
    // The bytes past the end complete the line; they must not be looked at.
    static const char cnf[] = "BOOT = cdrom:\\MAIN.EXE;1\r\n";
    char path[64];
    for (size_t length = 0; length < 14; length++) {
        CAPTURE(length);
        CHECK(shello::parseBootLine(cnf, length, path, sizeof(path)) != BootLine::FOUND);
    }
    // And the output stays inside of its buffer.
    char small[8 + 4] = {'x', 'x', 'x', 'x', 'x', 'x', 'x', 'x', 'g', 'a', 'r', 'd'};
    CHECK(shello::parseBootLine(cnf, sizeof(cnf) - 1, small, 8) == BootLine::UNKNOWN);
    CHECK(small[8] == 'g');
    CHECK(small[11] == 'd');
}

TEST_CASE("a word cut by the end of the sector does not count", "[bootline]") {
    static char cnf[2060];
    for (auto& c : cnf) c = ' ';
    static const char line[] = "\nBOOT = cdrom:\\MAIN.EXE;1TAIL\r\n";
    char path[64];
    // The sector ends right behind the 1.
    char* start = cnf + 2048 - (sizeof(line) - 1 - 6);
    for (size_t i = 0; i < sizeof(line) - 1; i++) start[i] = line[i];
    CHECK(shello::bootLineLength(cnf, sizeof(cnf)) == size_t(start - cnf) + 7);
    CHECK(shello::parseBootLine(cnf, shello::bootLineLength(cnf, sizeof(cnf)), path, sizeof(path)) ==
          BootLine::MISSING);
    // The same bytes, when that is all there is.
    CHECK(shello::bootLineLength(cnf, 2048) == 2048u);
    CHECK(shello::parseBootLine(cnf, 2048, path, sizeof(path)) == BootLine::FOUND);
}
