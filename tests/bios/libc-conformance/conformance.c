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

// Conformance test for the OpenBIOS A0-table C library. Every expected value
// here was measured on a retail kernel, so the same program passes on a
// console, on a retail image and on OpenBIOS. Needs no disc and no memory
// card.

#include <stdint.h>

#include "common/hardware/pcsxhw.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

#define A(i, ...) bioscall(0xa0, i, ##__VA_ARGS__, 0, 0, 0, 0, 0)

// clang-format off
CESTER_BODY(
uint32_t bioscall(uint32_t table, uint32_t index, ...);
void bioscallRegisters(uint32_t index, uint32_t *registers);
uint32_t bioscallTemporaries(uint32_t table, uint32_t index, ...);
static int g_qcmpCount;
static int intCmp(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }
static int neverEqualCmp(const void *a, const void *b) { g_qcmpCount++; return (*(const int *)a >> 8) > (*(const int *)b >> 8) ? 1 : -1; }
static int smallerCmp(const void *a, const void *b) { g_qcmpCount++; return -1; }
static int qCmp(const void *a, const void *b) { g_qcmpCount++; return (*(const int *)a >> 8) - (*(const int *)b >> 8); }
)

CESTER_TEST(todigit, test_instance,
    cester_assert_int_eq((int)A(0x0a, '0'), 0);
    cester_assert_int_eq((int)A(0x0a, '9'), 9);
    cester_assert_int_eq((int)A(0x0a, 'a'), 10);
    cester_assert_int_eq((int)A(0x0a, 'f'), 15);
    cester_assert_int_eq((int)A(0x0a, 'g'), 16);
    cester_assert_int_eq((int)A(0x0a, 'z'), 35);
    cester_assert_int_eq((int)A(0x0a, 'A'), 10);
    cester_assert_int_eq((int)A(0x0a, 'Z'), 35);
    cester_assert_int_eq((int)A(0x0a, '!'), 9999999);
    cester_assert_int_eq((int)A(0x0a, 0x7f), 9999999);
    cester_assert_int_eq((int)A(0x0a, 0x80), 9999999);
    cester_assert_int_eq((int)A(0x0a, 0xe1), 9999999);
)

CESTER_TEST(strtoul_and_strtol, test_instance,
    char *e;
    const char *minus1 = "-1";
    const char *plus5 = "+5";
    cester_assert_uint_eq((unsigned)A(0x0c, "123", &e, 10), 123);
    cester_assert_uint_eq((unsigned)A(0x0c, minus1, &e, 10), 0);
    cester_assert_int_eq((int)(e - minus1), 0);
    cester_assert_uint_eq((unsigned)A(0x0c, "ffffffff", &e, 16), 0xffffffff);
    cester_assert_uint_eq((unsigned)A(0x0c, "zz", &e, 36), 1295);
    cester_assert_uint_eq((unsigned)A(0x0c, plus5, &e, 10), 0);
    cester_assert_int_eq((int)(e - plus5), 0);
    cester_assert_int_eq((int)A(0x0d, minus1, &e, 10), -1);
    cester_assert_int_eq((int)(e - minus1), 2);
    cester_assert_int_eq((int)A(0x0d, "0x1f", &e, 10), 31);
    cester_assert_int_eq((int)A(0x0d, "9999999999", &e, 10), 1410065407);
    cester_assert_int_eq((int)A(0x0d, "+5", &e, 10), 0);
)

CESTER_TEST(atoi_atol_atob, test_instance,
    cester_assert_int_eq((int)A(0x10, "017"), 15);
    cester_assert_int_eq((int)A(0x10, "0x1f"), 31);
    cester_assert_int_eq((int)A(0x10, "123"), 123);
    cester_assert_int_eq((int)A(0x10, "o17"), 0);
    cester_assert_int_eq((int)A(0x11, "017"), 15);
    int v = 77;
    const char *hex = "0x1f";
    const char *r = (const char *)A(0x12, hex, &v);
    cester_assert_int_eq(v, 31);
    cester_assert_int_eq((int)(r - hex), 4);
    v = 77;
    A(0x12, "123", &v);
    cester_assert_int_eq(v, 123);
)

CESTER_TEST(strspn_strcspn, test_instance,
    cester_assert_uint_eq((unsigned)A(0x21, "aabxaaaa", "a"), 2);
    cester_assert_uint_eq((unsigned)A(0x21, "xaa", "a"), 0);
    cester_assert_uint_eq((unsigned)A(0x21, "abc", "cba"), 3);
    cester_assert_uint_eq((unsigned)A(0x22, "bbaxxxxx", "a"), 2);
    cester_assert_uint_eq((unsigned)A(0x22, "aabxaaaa", "a"), 0);
)

CESTER_TEST(strpbrk, test_instance,
    const char *nomatch = "abc";
    cester_assert_ptr_equal((void *)A(0x20, nomatch, "xyz"), (void *)nomatch);
    const char *xaa = "xaa";
    cester_assert_ptr_equal((void *)A(0x20, xaa, "a"), (void *)(xaa + 1));
    cester_assert_ptr_equal((void *)A(0x20, "", "a"), NULL);
)

CESTER_TEST(strstr, test_instance,
    cester_assert_ptr_equal((void *)A(0x24, "aaab", "aab"), NULL);
    const char *hello = "hello";
    cester_assert_ptr_equal((void *)A(0x24, hello, "ll"), (void *)(hello + 2));
    cester_assert_ptr_equal((void *)A(0x24, "hello", ""), NULL);
    const char *abcabd = "abcabd";
    cester_assert_ptr_equal((void *)A(0x24, abcabd, "abd"), (void *)(abcabd + 3));
)

CESTER_TEST(strcmp_strncmp, test_instance,
    cester_assert_int_eq((int)A(0x17, "\xff", "\x01"), -2);
    cester_assert_int_eq((int)A(0x17, "a", "\x80"), 225);
    cester_assert_int_eq((int)A(0x17, 0, "a"), -1);
    cester_assert_int_eq((int)A(0x17, "a", 0), 1);
    cester_assert_int_eq((int)A(0x17, 0, 0), 0);
    cester_assert_int_eq((int)A(0x18, "abd", "abc", 2), 0);
    cester_assert_int_eq((int)A(0x18, "abd", "abc", 3), 1);
    cester_assert_int_eq((int)A(0x18, 0, "a", 1), -1);
)

CESTER_TEST(strlen_and_null_guards, test_instance,
    cester_assert_int_eq((int)A(0x1b, ""), 0);
    cester_assert_int_eq((int)A(0x1b, "abcd"), 4);
    cester_assert_int_eq((int)A(0x1b, 0), 0);
    char buf[8];
    syscall_strcpy(buf, "abc");
    cester_assert_ptr_equal((void *)A(0x15, buf, 0), NULL);
    cester_assert_ptr_equal((void *)A(0x15, 0, buf), NULL);
    cester_assert_ptr_equal((void *)A(0x19, buf, 0), NULL);
    cester_assert_ptr_equal((void *)A(0x19, 0, buf), NULL);
)

CESTER_TEST(strncpy_negative, test_instance,
    char buf[8];
    syscall_strcpy(buf, "zzz");
    void *r = (void *)A(0x1a, buf, "abc", -1);
    cester_assert_ptr_equal(r, (void *)buf);
    cester_assert_int_eq(buf[0], 'z');
    cester_assert_int_eq(buf[1], 'z');
    cester_assert_int_eq(buf[2], 'z');
    cester_assert_ptr_equal((void *)A(0x1a, buf, 0, 2), NULL);
    cester_assert_ptr_equal((void *)A(0x1a, 0, buf, 2), NULL);
)

CESTER_TEST(memset_memcpy_memchr, test_instance,
    char buf[8];
    syscall_strcpy(buf, "ABCDEFG");
    cester_assert_ptr_equal((void *)A(0x2b, buf, 0x1fe, 0), NULL);
    cester_assert_int_eq(buf[0], 'A');
    cester_assert_ptr_equal((void *)A(0x2b, buf, 0x1fe, -1), NULL);
    cester_assert_int_eq(buf[0], 'A');
    cester_assert_ptr_equal((void *)A(0x2b, buf, 0x1fe, 1), (void *)buf);
    cester_assert_int_eq((unsigned char)buf[0], 0xfe);
    char dst[8];
    syscall_strcpy(dst, "ABCDEFG");
    cester_assert_ptr_equal((void *)A(0x2a, dst, "xyz", -1), (void *)dst);
    cester_assert_int_eq(dst[0], 'A');
    A(0x2a, dst, "xyz", 3);
    cester_assert_int_eq(dst[0], 'x');
    const char *hay = "hello";
    cester_assert_ptr_equal((void *)A(0x2e, hay, 'l', 1), NULL);
    cester_assert_ptr_equal((void *)A(0x2e, hay, 'l', 3), (void *)(hay + 2));
    cester_assert_ptr_equal((void *)A(0x2e, 0, 'a', 4), NULL);
)

// What the memory functions leave in the registers. Private Collection -
// Tokimeki Memorial (Japan) calls a function without its argument right after
// memcpy, and so gives it the a0 memcpy has left.
CESTER_TEST(memory_functions_registers, test_instance,
    static uint8_t buffer[64];
    const uint32_t s = (uint32_t)buffer;
    const uint32_t d = s + 32;
    // The function, a0, a1, a2, then v0, v1, a0, a1, a2 after the call. v1 is
    // 0x1111 and a3 0x3333 before it.
    const uint32_t calls[][9] = {
        {0x2a, d, s, 20, d, d, d + 20, s + 20, 0},
        {0x2a, d, s, 0, d, d, d, s, 0},
        {0x2a, 0, s, 20, 0, 0x1111, 0, s, 20},
        {0x2b, d, 0x141, 20, d, d, d + 20, 0x41, 0},
        {0x2b, d, 0x41, 0, 0, 0x1111, d, 0x41, 0},
        {0x2b, 0, 0x41, 20, 0, 0x1111, 0, 0x41, 20},
        {0x27, s, d, 20, s, s, s + 20, d + 20, 0},
        {0x27, s, d, 0, s, s, s, d, 0},
        {0x27, 0, d, 20, 0, 0x1111, 0, d, 20},
        {0x28, d, 20, 7, d, d, d + 20, 0, 7},
        {0x28, d, 0, 7, 0, 0x1111, d, 0, 7},
        {0x28, 0, 20, 7, 0, 0x1111, 0, 20, 7},
        {0x2c, d, s, 20, d, d, d + 20, s + 20, 0},
        {0x2c, s + 8, s, 20, s + 8, s + 8, s + 7, s - 1, 0xffffffff},
    };
    for (unsigned i = 0; i < sizeof(calls) / sizeof(calls[0]); i++) {
        uint32_t registers[6] = {0, 0x1111, calls[i][1], calls[i][2], calls[i][3], 0x3333};
        bioscallRegisters(calls[i][0], registers);
        for (unsigned j = 0; j < 5; j++) cester_assert_uint_eq(calls[i][4 + j], registers[j]);
        cester_assert_uint_eq(0x3333, registers[5]);
    }
)

// The same for the string and number functions. Ready 2 Rumble Boxing (Europe)
// uses the a0 it had before rand after it.
CESTER_TEST(string_functions_registers, test_instance,
    static char buffer[64];
    static const char initial[] = "abcde\0XYZ\0abcde\0abXde\0\x81\x82";
    const uint32_t s = (uint32_t)buffer;
    const uint32_t xyz = s + 6;
    const uint32_t same = s + 10;
    const uint32_t other = s + 16;
    const uint32_t high = s + 22;
    const uint32_t empty = s + 24;
    const uint32_t d = s + 40;
    // The function, a0, a1, a2, then v0, a0, a1, a2 after the call.
    const uint32_t calls[][8] = {
        // abs, labs
        {0x0e, 5, 1, 2, 5, 5, 1, 2},
        {0x0e, -5, 1, 2, 5, -5, 1, 2},
        {0x0f, -5, 1, 2, 5, -5, 1, 2},
        // strcat
        {0x15, s, xyz, 2, s, s + 9, xyz + 4, 2},
        {0x15, s, empty, 2, s, s + 6, empty + 1, 2},
        {0x15, 0, xyz, 2, 0, 0, xyz, 2},
        {0x15, s, 0, 2, 0, s, 0, 2},
        // strncat
        {0x16, s, xyz, 2, s, s + 7, xyz + 3, -1},
        {0x16, s, xyz, 3, s, s + 9, xyz + 4, 0},
        {0x16, s, xyz, 9, s, s + 9, xyz + 4, 6},
        {0x16, s, xyz, 0, s, s + 5, xyz + 1, -1},
        {0x16, s, xyz, -1, s, s + 5, xyz + 1, -2},
        {0x16, s, empty, 0, s, s + 6, empty + 1, 0},
        {0x16, 0, xyz, 3, 0, 0, xyz, 3},
        {0x16, s, 0, 3, 0, s, 0, 3},
        // strcmp
        {0x17, s, same, 2, 0, s + 6, same + 6, 2},
        {0x17, s, other, 2, 'c' - 'X', s + 2, other + 2, 2},
        {0x17, high, s, 2, -0x7f - 'a', high, s, 2},
        {0x17, 0, s, 2, -1, 0, s, 2},
        {0x17, s, 0, 2, 1, s, 0, 2},
        {0x17, 0, 0, 2, 0, 0, 0, 2},
        // strncmp
        {0x18, s, same, 9, 0, s + 6, same + 6, 3},
        {0x18, s, same, 6, 0, s + 6, same + 6, 0},
        {0x18, s, same, 3, 0, s + 3, same + 3, -1},
        {0x18, s, other, 5, 'c' - 'X', s + 2, other + 2, 2},
        {0x18, s, other, 0, 0, s, other, -1},
        {0x18, s, other, -1, 0, s, other, -2},
        {0x18, 0, s, 3, -1, 0, s, 3},
        {0x18, s, 0, 3, 1, s, 0, 2},
        {0x18, 0, 0, 3, 0, 0, 0, 3},
        // strcpy
        {0x19, d, s, 2, d, d + 6, s + 6, 2},
        {0x19, d, empty, 2, d, d + 1, empty + 1, 2},
        {0x19, 0, s, 2, 0, 0, s, 2},
        {0x19, s, 0, 2, 0, s, 0, 2},
        // strncpy
        {0x1a, d, s, 3, d, d + 3, s + 3, 3},
        {0x1a, d, s, 6, d, d + 6, s + 6, 6},
        {0x1a, d, s, 9, d, d + 9, s + 6, 9},
        {0x1a, d, s, 0, d, d, s, 0},
        {0x1a, d, s, -1, d, d, s, -1},
        {0x1a, 0, s, 3, 0, 0, s, 3},
        {0x1a, s, 0, 3, 0, s, 0, 3},
        // strlen
        {0x1b, s, 1, 2, 5, s + 6, 1, 2},
        {0x1b, empty, 1, 2, 0, empty + 1, 1, 2},
        {0x1b, 0, 1, 2, 0, 0, 1, 2},
        // index, strchr
        {0x1c, s, 'c', 2, s + 2, s + 2, 'c', 2},
        {0x1c, s, 'z', 2, 0, s + 6, 'z', 2},
        {0x1c, s, 0, 2, s + 5, s + 5, 0, 2},
        {0x1c, s, 0x163, 2, s + 2, s + 2, 'c', 2},
        {0x1c, high, 0x82, 2, high + 1, high + 1, -0x7e, 2},
        {0x1c, 0, 'c', 2, 0, 0, 'c', 2},
        {0x1e, s, 'c', 2, s + 2, s + 2, 'c', 2},
        {0x1e, s, 'z', 2, 0, s + 6, 'z', 2},
        // rindex, strrchr
        {0x1d, s, 'c', 2, s + 2, s + 2, 'c', 2},
        {0x1d, s, 'z', 2, 0, s - 1, 'z', 2},
        {0x1d, s, 0, 2, s + 5, s + 5, 0, 2},
        {0x1d, high, 0x81, 2, high, high, -0x7f, 2},
        {0x1d, 0, 'c', 2, 0, 0, 'c', 2},
        {0x1f, s, 'c', 2, s + 2, s + 2, 'c', 2},
        {0x1f, s, 'z', 2, 0, s - 1, 'z', 2},
        // toupper, tolower
        {0x25, 'a', 1, 2, 'A', 'A', 1, 2},
        {0x25, 'z', 1, 2, 'Z', 'Z', 1, 2},
        {0x25, '{', 1, 2, '{', '{', 1, 2},
        {0x25, 0x161, 1, 2, 'A', 'A', 1, 2},
        {0x25, -1, 1, 2, -1, -1, 1, 2},
        {0x25, 0xe4, 1, 2, -0x1c, -0x1c, 1, 2},
        {0x26, 'A', 1, 2, 'a', 'a', 1, 2},
        {0x26, 'Z', 1, 2, 'z', 'z', 1, 2},
        {0x26, '@', 1, 2, '@', '@', 1, 2},
        {0x26, '[', 1, 2, '[', '[', 1, 2},
        {0x26, 0x141, 1, 2, 'a', 'a', 1, 2},
        {0x26, -1, 1, 2, -1, -1, 1, 2},
        {0x26, 0xe4, 1, 2, -0x1c, -0x1c, 1, 2},
        // bcmp, memcmp
        {0x29, s, same, 5, 0, s + 5, same + 5, -1},
        {0x29, s, other, 5, 0, s + 3, other + 3, 2},
        {0x2d, s, same, 5, 0, s + 5, same + 5, -1},
        {0x2d, s, other, 5, 0, s + 3, other + 3, 2},
        {0x2d, s + 1, other, 3, 1, s + 2, other + 1, 2},
        {0x2d, s, other, 0, 0, s, other, -1},
        {0x2d, s, other, -1, 0, s, other, -2},
        {0x2d, 0, s, 5, 0, 0, s, 5},
        {0x2d, s, 0, 5, 0, s, 0, 4},
        // memchr
        {0x2e, s, 'c', 5, s + 2, s + 3, 'c', 1},
        {0x2e, s, 'c', 3, s + 2, s + 3, 'c', -1},
        {0x2e, s, 'z', 5, 0, s + 5, 'z', -1},
        {0x2e, s, 0x163, 5, s + 2, s + 3, 'c', 1},
        {0x2e, s, 'c', 0, 0, s, 'c', -1},
        {0x2e, s, 'c', -1, 0, s, 'c', -2},
        {0x2e, 0, 'c', 5, 0, 0, 'c', 5},
        // srand, rand
        {0x30, 0x12345678, 1, 2, 0x7777, 0x12345678, 1, 2},
        {0x2f, 0x4440, 1, 2, 0x0b71, 0x4440, 1, 2},
        {0x2f, 0x4440, 1, 2, 0x6f47, 0x4440, 1, 2},
    };
    for (unsigned i = 0; i < sizeof(calls) / sizeof(calls[0]); i++) {
        for (unsigned j = 0; j < sizeof(buffer); j++) buffer[j] = j < sizeof(initial) ? initial[j] : 0;
        uint32_t registers[6] = {0x7777, 0x1111, calls[i][1], calls[i][2], calls[i][3], 0x3333};
        bioscallRegisters(calls[i][0], registers);
        cester_assert_uint_eq(calls[i][4], registers[0]);
        for (unsigned j = 0; j < 3; j++) cester_assert_uint_eq(calls[i][5 + j], registers[2 + j]);
        // Only strncpy uses a3, for the last character it has copied.
        if (calls[i][0] != 0x1a) cester_assert_uint_eq(0x3333, registers[5]);
    }
)

CESTER_TEST(memmove, test_instance,
    char buf[17];
    // The destination starts inside the source: 9 bytes move for a count of 8.
    syscall_strcpy(buf, "ABCDEFGHIJKLMNOP");
    cester_assert_ptr_equal((void *)A(0x2c, buf + 4, buf, 8), (void *)(buf + 4));
    cester_assert_int_eq(syscall_strcmp(buf, "ABCDABCDEFGHINOP"), 0);
    syscall_strcpy(buf, "ABCDEFGHIJKLMNOP");
    cester_assert_ptr_equal((void *)A(0x2c, buf, buf + 4, 8), (void *)buf);
    cester_assert_int_eq(syscall_strcmp(buf, "EFGHIJKLIJKLMNOP"), 0);
    // It does not when the count ends where the destination starts.
    syscall_strcpy(buf, "ABCDEFGHIJKLMNOP");
    A(0x2c, buf + 4, buf, 4);
    cester_assert_int_eq(syscall_strcmp(buf, "ABCDABCDIJKLMNOP"), 0);
    syscall_strcpy(buf, "ABCDEFGHIJKLMNOP");
    A(0x2c, buf + 4, buf, 0);
    A(0x2c, buf + 4, buf, -1);
    cester_assert_int_eq(syscall_strcmp(buf, "ABCDEFGHIJKLMNOP"), 0);
)

CESTER_TEST(strncat, test_instance,
    char buf[16];
    syscall_strcpy(buf, "abc");
    A(0x16, buf, "def", -1);
    A(0x16, buf, "def", 0);
    cester_assert_int_eq(syscall_strcmp(buf, "abc"), 0);
    cester_assert_ptr_equal((void *)A(0x16, buf, "def", 2), (void *)buf);
    cester_assert_int_eq(syscall_strcmp(buf, "abcde"), 0);
    A(0x16, buf, "fgh", 5);
    cester_assert_int_eq(syscall_strcmp(buf, "abcdefgh"), 0);
)

// Only the fragments inside the string: a retail kernel can return more after
// the last one.
CESTER_TEST(strtok, test_instance,
    static const char *one[] = {"", "EXT", "ND"};
    static const char *repeated[] = {"a", "", "d"};
    static const char *two[] = {"", "", "TEXT", "", "", "END"};
    char buf[16];
    char *t;
    syscall_strcpy(buf, ",,TEXT,,,END");
    for (unsigned i = 0; i < 3; i++) {
        t = (char *)A(0x23, i ? NULL : buf, ",");
        cester_assert_ptr_not_equal(t, NULL);
        cester_assert_int_eq(syscall_strcmp(t, one[i]), 0);
    }
    char list[16];
    syscall_strcpy(list, "a,,b,,,cd,e");
    for (unsigned i = 0; i < 3; i++) {
        t = (char *)A(0x23, i ? NULL : list, ",,");
        cester_assert_ptr_not_equal(t, NULL);
        cester_assert_int_eq(syscall_strcmp(t, repeated[i]), 0);
    }
    for (unsigned i = 0; i < 6; i++) {
        t = (char *)A(0x23, i ? NULL : buf, ",.");
        cester_assert_ptr_not_equal(t, NULL);
        cester_assert_int_eq(syscall_strcmp(t, two[i]), 0);
    }
    cester_assert_int_eq(syscall_strcmp(buf, ",,TEXT,,,END"), 0);
    cester_assert_ptr_equal((void *)A(0x23, "", ","), NULL);
)

// Only the destination is checked: a NULL source is read as address zero.
CESTER_TEST(memcpy_memmove_null_source, test_instance,
    volatile const uint8_t *low = (volatile const uint8_t *)0x80000000;
    static const int calls[] = {0x2a, 0x2c};
    for (unsigned c = 0; c < 2; c++) {
        uint8_t buf[9];
        for (unsigned i = 0; i < 9; i++) buf[i] = ~low[i];
        cester_assert_ptr_equal((void *)A(calls[c], buf, 0, 8), (void *)buf);
        unsigned wrong = 0;
        for (unsigned i = 0; i < 8; i++) wrong += buf[i] != low[i];
        cester_assert_uint_eq(wrong, 0);
        cester_assert_uint_eq(buf[8], (uint8_t)~low[8]);
        cester_assert_ptr_equal((void *)A(calls[c], 0, buf, 0), NULL);
    }
)

CESTER_TEST(memcmp_bcmp, test_instance,
    cester_assert_int_eq((int)A(0x2d, "\x01\x09zz", "\x01\x05zz", 3), 0);
    cester_assert_int_eq((int)A(0x2d, "abcd", "abcd", 4), 0);
    cester_assert_int_eq((int)A(0x29, "\x01\x09zz", "\x01\x05zz", 3), 0);
    char buf[4];
    cester_assert_int_eq((int)A(0x2d, 0, buf, 2), 0);
    cester_assert_int_eq((int)A(0x2d, buf, 0, 2), 0);
)

CESTER_TEST(lsearch, test_instance,
    static int arr[20];
    for (int i = 0; i < 20; i++) arr[i] = i * 10;
    int k;
    k = 20;
    cester_assert_ptr_equal((void *)A(0x35, &k, arr, 5, 4, intCmp), (void *)&arr[2]);
    k = 15;
    cester_assert_ptr_equal((void *)A(0x35, &k, arr, 5, 4, intCmp), NULL);
)

CESTER_TEST(bsearch_nel8, test_instance,
    static int arr[20];
    for (int i = 0; i < 20; i++) arr[i] = i * 10;
    int k;
    k = 0;
    cester_assert_ptr_equal((void *)A(0x36, &k, arr, 8, 4, intCmp), (void *)&arr[0]);
    k = 50;
    cester_assert_ptr_equal((void *)A(0x36, &k, arr, 8, 4, intCmp), (void *)&arr[5]);
    k = 70;
    cester_assert_ptr_equal((void *)A(0x36, &k, arr, 8, 4, intCmp), (void *)&arr[7]);
    k = 80;
    cester_assert_ptr_equal((void *)A(0x36, &k, arr, 8, 4, intCmp), (void *)&arr[8]);
    k = 5;
    cester_assert_ptr_equal((void *)A(0x36, &k, arr, 8, 4, intCmp), NULL);
    k = 25;
    cester_assert_ptr_equal((void *)A(0x36, &k, arr, 8, 4, intCmp), NULL);
)

CESTER_TEST(qsort_order_and_comparisons, test_instance,
    // The retail qsort allocates scratch from the heap for each swap, so the
    // heap must be live (as in the zp3 probe); the OpenBIOS one does not need
    // it but tolerates it.
    static uint32_t qheap[256];
    syscall_userInitheap(qheap, sizeof(qheap));
    static int a2[2] = {512, 513};
    g_qcmpCount = 0;
    A(0x31, a2, 2, 4, qCmp);
    cester_assert_int_eq(g_qcmpCount, 1);
    cester_assert_int_eq(a2[0], 512);
    cester_assert_int_eq(a2[1], 513);

    static int a3[3] = {3328, 8449, 4866};
    g_qcmpCount = 0;
    A(0x31, a3, 3, 4, qCmp);
    cester_assert_int_eq(g_qcmpCount, 4);
    cester_assert_int_eq(a3[0], 3328);
    cester_assert_int_eq(a3[1], 4866);
    cester_assert_int_eq(a3[2], 8449);

    static int a4[4] = {11520, 7169, 9474, 7683};
    g_qcmpCount = 0;
    A(0x31, a4, 4, 4, qCmp);
    cester_assert_int_eq(g_qcmpCount, 5);
    cester_assert_int_eq(a4[0], 7169);
    cester_assert_int_eq(a4[1], 7683);
    cester_assert_int_eq(a4[2], 9474);
    cester_assert_int_eq(a4[3], 11520);
)

// These compare functions say "smaller" for the pivot itself. The retail qsort
// stays inside the array all the same.
CESTER_TEST(qsort_compare_never_says_equal, test_instance,
    static uint32_t qheap[256];
    syscall_userInitheap(qheap, sizeof(qheap));
    static int a[8] = {0x7fff0000, 0x301, 0x102, 0x303, 0x104, 0x305, 0x206, 0x7fff0001};
    static const int never[6] = {0x102, 0x104, 0x206, 0x305, 0x301, 0x303};
    g_qcmpCount = 0;
    A(0x31, a + 1, 6, 4, neverEqualCmp);
    cester_assert_int_eq(g_qcmpCount, 14);
    for (int i = 0; i < 6; i++) cester_assert_int_eq(a[i + 1], never[i]);

    static int b[8] = {0x7fff0000, 1, 2, 3, 4, 5, 6, 0x7fff0001};
    static const int smaller[6] = {5, 1, 4, 2, 6, 3};
    g_qcmpCount = 0;
    A(0x31, b + 1, 6, 4, smallerCmp);
    cester_assert_int_eq(g_qcmpCount, 20);
    for (int i = 0; i < 6; i++) cester_assert_int_eq(b[i + 1], smaller[i]);

    cester_assert_int_eq(a[0], 0x7fff0000);
    cester_assert_int_eq(a[7], 0x7fff0001);
    cester_assert_int_eq(b[0], 0x7fff0000);
    cester_assert_int_eq(b[7], 0x7fff0001);
)

CESTER_TEST(calloc_fail_returns_null_without_touching_low_ram, test_instance,
    // A 64-byte heap cannot satisfy a 132-byte request, so the allocation
    // fails. Retail returns 0 and leaves memory alone; the unfixed OpenBIOS
    // zeroed 132 bytes through the null pointer, wiping low RAM. The window is
    // 33 words so the test can restore whatever the bug corrupted.
    static uint32_t heap[16];
    uint32_t saved[33];
    volatile uint32_t *low = (volatile uint32_t *)0xa0000000;
    syscall_userInitheap(heap, sizeof(heap));
    int irqs = enterCriticalSection();
    for (unsigned i = 0; i < 33; i++) saved[i] = low[i];
    void *r = (void *)A(0x37, 1, 0x84);
    uint32_t after = low[32];
    for (unsigned i = 0; i < 33; i++) low[i] = saved[i];
    if (irqs) leaveCriticalSection();
    cester_assert_ptr_equal(r, NULL);
    cester_assert_uint_eq(after, saved[32]);
)

// What the console output functions leave in the registers. Big Strike Bowling
// (USA) uses t5 without setting it, as an index, after a write to the console.
CESTER_TEST(console_output_registers, test_instance,
    static const char text[] = "text\n";
    // The function, a0, a1, a2, then a1 and a2 after the call.
    const uint32_t calls[][6] = {
        {0x35, 1, (uint32_t)text, 5, 2, 5},
        {0x35, 1, (uint32_t)text, 1, 2, 1},
        {0x3d, 'x', 0, 0, 2, 1},
        {0x3d, '\n', 0, 0, 2, 1},
        {0x3f, (uint32_t)text, 0, 0, 2, 1},
    };
    for (unsigned i = 0; i < sizeof(calls) / sizeof(calls[0]); i++) {
        uint32_t after[8];
        bioscallTemporaries(0xb0, calls[i][0], calls[i][1], calls[i][2], calls[i][3], after);
        cester_assert_uint_eq(calls[i][5], after[1]);
        // t5, t6, t7 and t9
        cester_assert_uint_eq(0, after[3]);
        cester_assert_uint_eq(0, after[4]);
        cester_assert_uint_eq(0, after[5]);
        cester_assert_uint_eq(0, after[7]);
        // a1, t4 and t8 come from the console driver, and the loader that starts
        // this test on a console often has its own.
        if (!pcsx_present()) continue;
        cester_assert_uint_eq(calls[i][4], after[0]);
        cester_assert_uint_eq(1, after[2]);
        cester_assert_uint_eq(1, after[6]);
    }
)

CESTER_TEST(no_function_entries_return_zero, test_instance,
    cester_assert_int_eq((int)A(0x73, 0x1234), 0);
    // The SCPH-1000's table ends at AEh, and calling a later entry jumps to
    // address zero. GetSystemInfo, B4h, tells the two kinds of kernel apart.
    if (((volatile uint32_t *)0x200)[0xb4] == 0) return;
    cester_assert_int_eq((int)A(0xb0, 0x1234), 0);
    cester_assert_int_eq((int)A(0xb1, 0x1234), 0);
    cester_assert_int_eq((int)A(0xb3, 0x1234), 0);
)
