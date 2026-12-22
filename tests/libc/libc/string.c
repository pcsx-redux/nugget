/*

MIT License

Copyright (c) 2020 PCSX-Redux authors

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

#include "common/psxlibc/string.h"

#include "common/psxlibc/setjmp.h"
#include "common/syscalls/syscalls.h"

// clang-format off

CESTER_TEST(strcpy, test_instance,
    char b[32];
    char * s;

    b[16] = 'a';
    b[17] = 'b';
    b[18] = 'c';
    b[19] = 0;

    s = syscall_strcpy(b, b + 16);
    cester_assert_ptr_equal(b, s);
    cester_assert_str_equal(b, b + 16);
)

CESTER_TEST(memset, test_instance,
    char b[9];
    char * s;

    b[8] = 0;
    s = syscall_memset(b, 's', sizeof(b) - 1);
    cester_assert_ptr_equal(b, s);
    cester_assert_str_equal("ssssssss", b);
)

CESTER_TEST(strncpyBigger, test_instance,
    char b[8];
    char * s;

    syscall_memset(b, 0, sizeof(b));
    s = syscall_strncpy(b, "0123456789abcdef", sizeof(b) - 1);
    cester_assert_ptr_equal(b, s);
    cester_assert_str_equal("0123456", b);
)

CESTER_TEST(strncpySmaller, test_instance,
    char b[8] = { 'x', 'x', 'x', 'x', 'x', 'x', 'x', 'x'};
    char * s;

    s = syscall_strncpy(b, "abc", sizeof(b));
    cester_assert_ptr_equal(b, s);
    cester_assert_str_equal("abc", b);
    cester_assert_int_eq('a', b[0]);
    cester_assert_int_eq('b', b[1]);
    cester_assert_int_eq('c', b[2]);
    cester_assert_int_eq(0, b[3]);
    cester_assert_int_eq(0, b[4]);
    cester_assert_int_eq(0, b[5]);
    cester_assert_int_eq(0, b[6]);
    cester_assert_int_eq(0, b[7]);
)

CESTER_TEST(strncatBigger, test_instance,
    char b[8] = { 'a', 'b', 'c', 0, 'x', 'x', 'x', 'x' };
    char * s;

    s = syscall_strncat(b, "123456", 3);
    cester_assert_ptr_equal(b, s);
    cester_assert_str_equal("abc123", b);
    cester_assert_int_eq(0, b[6]);
    cester_assert_int_eq('x', b[7]);
)

CESTER_TEST(strncatSmaller, test_instance,
    char b[8] = { 'a', 'b', 'c', 0, 'x', 'x', 'x', 'x' };
    char * s;

    s = syscall_strncat(b, "123", 6);
    cester_assert_ptr_equal(b, s);
    cester_assert_str_equal("abc123", b);
    cester_assert_int_eq(0, b[6]);
    cester_assert_int_eq('x', b[7]);
)

CESTER_TEST(strchrTerminator, test_instance,
    char b[8] = { 'a', 'b', 'a', 0, 'a', 'x', 'x', 0 };
    char e[1] = { 0 };

    cester_assert_ptr_equal(b + 3, syscall_strchr(b, 0));
    cester_assert_ptr_equal(b + 3, syscall_strrchr(b, 0));
    cester_assert_ptr_equal(b + 3, syscall_index(b, 0));
    cester_assert_ptr_equal(b + 3, syscall_rindex(b, 0));
    cester_assert_ptr_equal(e, syscall_strchr(e, 0));
    cester_assert_ptr_equal(e, syscall_strrchr(e, 0));
)

CESTER_TEST(strchrCharacter, test_instance,
    char b[8] = { 'a', 'b', 'a', 0, 'a', 'x', 'x', 0 };
    char e[1] = { 0 };

    cester_assert_ptr_equal(b, syscall_strchr(b, 'a'));
    cester_assert_ptr_equal(b + 2, syscall_strrchr(b, 'a'));
    cester_assert_ptr_equal(b + 1, syscall_strchr(b, 'b'));
    cester_assert_ptr_equal(b + 1, syscall_strrchr(b, 'b'));
    cester_assert_null(syscall_strchr(b, 'x'));
    cester_assert_null(syscall_strrchr(b, 'x'));
    cester_assert_null(syscall_strchr(e, 'a'));
    cester_assert_null(syscall_strrchr(e, 'a'));
)

CESTER_TEST(strchrLowByte, test_instance,
    char b[4] = { 'a', (char)0xe9, 'a', 0 };

    cester_assert_ptr_equal(b + 1, syscall_strchr(b, 0xe9));
    cester_assert_ptr_equal(b + 1, syscall_strrchr(b, 0xe9));
    cester_assert_ptr_equal(b + 1, syscall_strchr(b, (char)0xe9));
    cester_assert_ptr_equal(b, syscall_strchr(b, 0x161));
    cester_assert_ptr_equal(b + 2, syscall_strrchr(b, 0x161));
    cester_assert_ptr_equal(b + 3, syscall_strchr(b, 0x100));
)

// These two are the ones in common/psxlibc/string.h, not the BIOS calls. Bytes
// compare as unsigned char.

CESTER_TEST(strcmpUnsigned, test_instance,
    cester_assert_int_gt(strcmp("\xff", "\x01"), 0);
    cester_assert_int_gt(strcmp("\x80", "\x7f"), 0);
    cester_assert_int_lt(strcmp("\x7f", "\x80"), 0);
    cester_assert_int_gt(strcmp("\x80", ""), 0);
    cester_assert_int_lt(strcmp("", "\x80"), 0);
    cester_assert_int_gt(strcmp("abc\xc3", "abcA"), 0);
    cester_assert_int_eq(0, strcmp("ab\xe9", "ab\xe9"));
    cester_assert_int_lt(strcmp("ab", "abc"), 0);
)

CESTER_TEST(strncmpUnsigned, test_instance,
    cester_assert_int_gt(strncmp("\xff", "\x01", 1), 0);
    cester_assert_int_gt(strncmp("\x80", "\x7f", 1), 0);
    cester_assert_int_lt(strncmp("", "\x80", 4), 0);
    cester_assert_int_gt(strncmp("abc\xc3", "abcA", 4), 0);
    cester_assert_int_eq(0, strncmp("abc\xc3", "abcA", 3));
    cester_assert_int_eq(0, strncmp("\xff", "\x01", 0));
    cester_assert_int_eq(0, strncmp("ab\xe9", "ab\xe9", 8));
)

// The character is converted to unsigned char first, so -1 and 0x1ff both
// find 0xff. strchr, strrchr and memset follow the same rule.

CESTER_TEST(memchrLowByte, test_instance,
    unsigned char b[4] = { 'a', 0xff, 0xe9, 'a' };

    cester_assert_ptr_equal(b, memchr(b, 'a', sizeof(b)));
    cester_assert_ptr_equal(b + 1, memchr(b, 0xff, sizeof(b)));
    cester_assert_ptr_equal(b + 1, memchr(b, -1, sizeof(b)));
    cester_assert_ptr_equal(b + 2, memchr(b, (char)0xe9, sizeof(b)));
    cester_assert_ptr_equal(b + 1, memchr(b, 0x1ff, sizeof(b)));
    cester_assert_null(memchr(b, -1, 1));
    cester_assert_null(memchr(b, 'x', sizeof(b)));
)

CESTER_TEST(strchrInlineLowByte, test_instance,
    char b[4] = { 'a', (char)0xff, (char)0xff, 0 };

    cester_assert_ptr_equal(b + 1, strchr(b, -1));
    cester_assert_ptr_equal(b + 1, strchr(b, 0xff));
    cester_assert_ptr_equal(b + 1, strchr(b, 0x1ff));
    cester_assert_ptr_equal(b + 2, strrchr(b, -1));
    cester_assert_ptr_equal(b + 2, strrchr(b, 0xff));
    cester_assert_ptr_equal(b + 3, strchr(b, 0x100));
)

CESTER_TEST(memsetLowByte, test_instance,
    unsigned char b[24];

    memset(b, 0, sizeof(b));
    memset(b + 1, -2, 20);
    cester_assert_uint_eq(0, b[0]);
    for (unsigned i = 1; i < 21; i++) cester_assert_uint_eq(0xfe, b[i]);
    cester_assert_uint_eq(0, b[21]);
    memset(b, 0x1ab, 4);
    for (unsigned i = 0; i < 4; i++) cester_assert_uint_eq(0xab, b[i]);
)
