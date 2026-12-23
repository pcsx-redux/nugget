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

#include "common/psxlibc/ctype.h"

#include <string.h>

// clang-format off

// Every value the ctype functions accept, EOF included, against the C locale.
// Nothing above 0x7f is in any class.

CESTER_TEST(ctypeClasses, test_instance,
    static const char punct[] = "!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~";
    static const char alnum[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    int wrong = 0;

    for (int c = -1; c < 256; c++) {
        int isPunct = c > 0 && strchr(punct, c) != NULL;
        int isAlnum = c > 0 && strchr(alnum, c) != NULL;
        int isCntrl = (c >= 0 && c <= 0x1f) || c == 0x7f;

        if (!!iscntrl(c) != isCntrl) wrong++;
        if (!!ispunct(c) != isPunct) wrong++;
        if (!!isalnum(c) != isAlnum) wrong++;
        if (!!isgraph(c) != (isPunct || isAlnum)) wrong++;
        if (!!isprint(c) != (isPunct || isAlnum || c == ' ')) wrong++;
        if (!!isascii(c) != (c >= 0 && c <= 0x7f)) wrong++;
    }
    cester_assert_int_eq(0, wrong);
)

CESTER_TEST(ctypeDel, test_instance,
    cester_assert_true(iscntrl(0x7f));
    cester_assert_false(isprint(0x7f));
    cester_assert_false(isgraph(0x7f));
    cester_assert_false(ispunct(0x7f));
    cester_assert_true(isprint('~'));
)
