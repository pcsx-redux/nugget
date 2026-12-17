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

// Fixture for the psyqo snitch report written through REPORT_WRITE. Each test
// lands on one property of the report; the pcsx-redux gtest PSYQo.Report*
// runs it under -testmode and checks the document. It fails on purpose.

#include "snitch_all.hpp"

TEST_CASE("fixture passes", "[report]") {
    int one = 1;
    CHECK(one == 1);
}

TEST_CASE("fixture fails <a> & <b>", "[report]") {
    int v = 3;
    CHECK((v & 1) < 0);

    // Longer than snitch::max_message_length and starting with < and &, so the
    // report's escaping has to survive a truncating & replacement.
    static char longMessage[snitch::max_message_length * 2 + 1];
    longMessage[0] = '<';
    longMessage[1] = '&';
    for (unsigned i = 2; i < sizeof(longMessage) - 1; i++) longMessage[i] = 'x';
    FAIL_CHECK(std::string_view(longMessage, sizeof(longMessage) - 1));
}

TEST_CASE("fixture fails twice", "[report]") {
    int two = 2;
    CHECK(two < 1);
    CHECK(two == 2);
    CHECK(two == 5);
}

TEST_CASE("fixture skips", "[report]") { SKIP_CHECK("not on this target <&>"); }

TEST_CASE("fixture hidden", "[.][report]") { CHECK(false); }
