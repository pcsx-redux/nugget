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

#include <stdio.h>

// Address 0 is plain RAM here, so a stray store lands rather than faults.
// The pointer goes through asm so the compiler cannot see it is null and
// turn the access into a trap.

// clang-format off

CESTER_BODY(
    static volatile char *nullByte(void) {
        volatile char *p = 0;
        __asm__("" : "+r"(p));
        return p;
    }
)

// C99 lets vsnprintf take a null buffer when n is 0, and it still has to
// return the length the full output would have had. EASTL's sprintf measures
// that way before formatting, so nothing may land at address 0.

CESTER_TEST(snprintfNullMeasures, test_instance,
    volatile char * zero = nullByte();
    char saved = *zero;
    int r;

    *zero = 'Z';
    r = snprintf(NULL, 0, "%d-%s", 42, "ab");
    cester_assert_int_eq('Z', *zero);
    *zero = saved;
    cester_assert_int_eq(5, r);
)

CESTER_TEST(snprintfZeroSizeWritesNothing, test_instance,
    char b[4] = { 'x', 'x', 'x', 'x' };
    int r;

    r = snprintf(b + 1, 0, "%d-%s", 42, "ab");
    cester_assert_int_eq(5, r);
    cester_assert_int_eq('x', b[0]);
    cester_assert_int_eq('x', b[1]);
)

CESTER_TEST(snprintfTruncates, test_instance,
    char b[4] = { 'x', 'x', 'x', 'x' };
    int r;

    r = snprintf(b, 3, "%d-%s", 42, "ab");
    cester_assert_int_eq(5, r);
    cester_assert_str_equal("42", b);
    cester_assert_int_eq('x', b[3]);
)

CESTER_TEST(snprintfMeasureThenFormat, test_instance,
    volatile char * zero = nullByte();
    char saved = *zero;
    char b[16];
    int n, r;

    *zero = 'Z';
    n = snprintf(NULL, 0, "%d-%s", 42, "ab");
    cester_assert_int_eq('Z', *zero);
    *zero = saved;
    cester_assert_int_eq(5, n);
    r = snprintf(b, n + 1, "%d-%s", 42, "ab");
    cester_assert_int_eq(5, r);
    cester_assert_str_equal("42-ab", b);
)

// Integer conversions, with what glibc prints for them. Left out is "%#x" of
// zero, where xprintf.h says it differs.

CESTER_BODY(
    static const struct {
        const char * format;
        int value;
        const char * expected;
    } s_integerFormats[] = {
        { "%d", 0, "0" },
        { "%d", 255, "255" },
        { "%d", (int)0x80000000, "-2147483648" },
        { "%i", 0, "0" },
        { "%i", 255, "255" },
        { "%i", -42, "-42" },
        { "%5d", 0, "    0" },
        { "%5d", 255, "  255" },
        { "%5d", (int)0x80000000, "-2147483648" },
        { "%-5d|", 0, "0    |" },
        { "%-5d|", 255, "255  |" },
        { "%-5d|", -42, "-42  |" },
        { "%05d", 0, "00000" },
        { "%05d", 255, "00255" },
        { "%05d", (int)0x80000000, "-2147483648" },
        { "%+d", 0, "+0" },
        { "%+d", 255, "+255" },
        { "%+d", -42, "-42" },
        { "% d", 0, " 0" },
        { "% d", 255, " 255" },
        { "% d", (int)0x80000000, "-2147483648" },
        { "%+05d", 0, "+0000" },
        { "%+05d", 255, "+0255" },
        { "%+05d", -42, "-0042" },
        { "% 05d", 0, " 0000" },
        { "% 05d", 255, " 0255" },
        { "% 05d", (int)0x80000000, "-2147483648" },
        { "%.3d", 0, "000" },
        { "%.3d", 255, "255" },
        { "%.3d", -42, "-042" },
        { "%5.3d", 0, "  000" },
        { "%5.3d", 255, "  255" },
        { "%5.3d", (int)0x80000000, "-2147483648" },
        { "%-5.3d|", 0, "000  |" },
        { "%-5.3d|", 255, "255  |" },
        { "%-5.3d|", -42, "-042 |" },
        { "%+.3d", 0, "+000" },
        { "%+.3d", 255, "+255" },
        { "%+.3d", (int)0x80000000, "-2147483648" },
        { "%.0d", 0, "" },
        { "%.0d", 255, "255" },
        { "%.0d", -42, "-42" },
        { "%.d", 0, "" },
        { "%.d", 255, "255" },
        { "%.d", (int)0x80000000, "-2147483648" },
        { "%5.0d", 0, "     " },
        { "%5.0d", 255, "  255" },
        { "%5.0d", -42, "  -42" },
        { "%+.0d", 0, "+" },
        { "%+.0d", 255, "+255" },
        { "%+.0d", (int)0x80000000, "-2147483648" },
        { "%u", 0, "0" },
        { "%u", 255, "255" },
        { "%u", -42, "4294967254" },
        { "%6u", 0, "     0" },
        { "%6u", 255, "   255" },
        { "%6u", (int)0x80000000, "2147483648" },
        { "%06u", 0, "000000" },
        { "%06u", 255, "000255" },
        { "%06u", -42, "4294967254" },
        { "%.0u", 0, "" },
        { "%.0u", 255, "255" },
        { "%.0u", (int)0x80000000, "2147483648" },
        { "%x", 0, "0" },
        { "%x", 255, "ff" },
        { "%x", -42, "ffffffd6" },
        { "%X", 0, "0" },
        { "%X", 255, "FF" },
        { "%X", (int)0x80000000, "80000000" },
        { "%8x", 0, "       0" },
        { "%8x", 255, "      ff" },
        { "%8x", -42, "ffffffd6" },
        { "%08x", 0, "00000000" },
        { "%08x", 255, "000000ff" },
        { "%08x", (int)0x80000000, "80000000" },
        { "%.4x", 0, "0000" },
        { "%.4x", 255, "00ff" },
        { "%.4x", -42, "ffffffd6" },
        { "%8.4x", 0, "    0000" },
        { "%8.4x", 255, "    00ff" },
        { "%8.4x", (int)0x80000000, "80000000" },
        { "%-8.4x|", 0, "0000    |" },
        { "%-8.4x|", 255, "00ff    |" },
        { "%-8.4x|", -42, "ffffffd6|" },
        { "%#x", 255, "0xff" },
        { "%#x", (int)0x80000000, "0x80000000" },
        { "%#X", 255, "0XFF" },
        { "%#X", -42, "0XFFFFFFD6" },
        { "%#8x", 255, "    0xff" },
        { "%#8x", (int)0x80000000, "0x80000000" },
        { "%-#8x|", 255, "0xff    |" },
        { "%-#8x|", -42, "0xffffffd6|" },
        { "%#010x", 255, "0x000000ff" },
        { "%#010x", (int)0x80000000, "0x80000000" },
        { "%#010X", 255, "0X000000FF" },
        { "%#010X", -42, "0XFFFFFFD6" },
        { "%#04x", 255, "0xff" },
        { "%#04x", (int)0x80000000, "0x80000000" },
        { "%#03x", 255, "0xff" },
        { "%#03x", -42, "0xffffffd6" },
        { "%#.4x", 255, "0x00ff" },
        { "%#.4x", (int)0x80000000, "0x80000000" },
        { "%#10.4x", 255, "    0x00ff" },
        { "%#10.4x", -42, "0xffffffd6" },
        { "%.0x", 0, "" },
        { "%.0x", 255, "ff" },
        { "%.0x", (int)0x80000000, "80000000" },
        { "%#.0x", 0, "" },
        { "%#.0x", 255, "0xff" },
        { "%#.0x", -42, "0xffffffd6" },
        { "%4.0x", 0, "    " },
        { "%4.0x", 255, "  ff" },
        { "%4.0x", (int)0x80000000, "80000000" },
        { "%o", 0, "0" },
        { "%o", 255, "377" },
        { "%o", -42, "37777777726" },
        { "%#o", 0, "0" },
        { "%#o", 255, "0377" },
        { "%#o", (int)0x80000000, "020000000000" },
        { "%#06o", 0, "000000" },
        { "%#06o", 255, "000377" },
        { "%#06o", -42, "037777777726" },
        { "%#.4o", 0, "0000" },
        { "%#.4o", 255, "0377" },
        { "%#.4o", (int)0x80000000, "020000000000" },
        { "%.0o", 0, "" },
        { "%.0o", 255, "377" },
        { "%.0o", -42, "37777777726" },
        { "%#.0o", 0, "0" },
        { "%#.0o", 255, "0377" },
        { "%#.0o", (int)0x80000000, "020000000000" },
        { "%06o", 0, "000000" },
        { "%06o", 255, "000377" },
        { "%06o", -42, "37777777726" },
        { "%0d", 0, "0" },
        { "%0d", 255, "255" },
        { "%0d", (int)0x80000000, "-2147483648" },
        { "%0i", 0, "0" },
        { "%0i", 255, "255" },
        { "%0i", -42, "-42" },
        { "%0x", 0, "0" },
        { "%0x", 255, "ff" },
        { "%0x", (int)0x80000000, "80000000" },
        { "%0X", 0, "0" },
        { "%0X", 255, "FF" },
        { "%0X", -42, "FFFFFFD6" },
        { "%0u", 0, "0" },
        { "%0u", 255, "255" },
        { "%0u", (int)0x80000000, "2147483648" },
        { "%0o", 0, "0" },
        { "%0o", 255, "377" },
        { "%0o", -42, "37777777726" },
        { "%01d", 0, "0" },
        { "%01d", 255, "255" },
        { "%01d", (int)0x80000000, "-2147483648" },
        { "%+0d", 0, "+0" },
        { "%+0d", 255, "+255" },
        { "%+0d", -42, "-42" },
        { "%+01d", 0, "+0" },
        { "%+01d", 255, "+255" },
        { "%+01d", (int)0x80000000, "-2147483648" },
        { "% 01d", 0, " 0" },
        { "% 01d", 255, " 255" },
        { "% 01d", -42, "-42" },
        { "%+02d", 0, "+0" },
        { "%+02d", 255, "+255" },
        { "%+02d", (int)0x80000000, "-2147483648" },
        { "%#01o", 0, "0" },
        { "%#01o", 255, "0377" },
        { "%#01o", -42, "037777777726" },
        { "%#0o", 0, "0" },
        { "%#0o", 255, "0377" },
        { "%#0o", (int)0x80000000, "020000000000" },
        { "%05.0d", 0, "     " },
        { "%#05.0x", 0, "     " },
        { "%#010.9x", 255, "0x0000000ff" },
        { "%#010.9x", -42, "0x0ffffffd6" },
        { "%#.0X", 0, "" },
        { "%#.0X", 255, "0XFF" },
        { "%#.0X", (int)0x80000000, "0X80000000" },
        { "%-05d|", 0, "0    |" },
        { "%-05d|", 42, "42   |" },
        { "%-05d|", -42, "-42  |" },
        { "%0-5d|", 42, "42   |" },
        { "%-+05d|", 42, "+42  |" },
        { "%-08x|", 255, "ff      |" },
        { "%-#08x|", 255, "0xff    |" },
        { "%-06o|", 8, "10    |" },
        { "%-06u|", 42, "42    |" },
        { "%05.3d", 0, "  000" },
        { "%05.3d", 42, "  042" },
        { "%05.3d", -42, " -042" },
        { "%05.d", 42, "   42" },
        { "%+06.3d", 42, "  +042" },
        { "%08.4x", 255, "    00ff" },
        { "%#08.3x", 255, "   0x0ff" },
        { "%06.3o", 8, "   010" },
        { "%06.3u", 42, "   042" },
        { "%-06.3d|", 42, "042   |" },
    };
)

CESTER_TEST(integerFormats, test_instance,
    char b[40];

    for (unsigned i = 0; i < sizeof(s_integerFormats) / sizeof(s_integerFormats[0]); i++) {
        const char * expected = s_integerFormats[i].expected;
        int r = snprintf(b, sizeof(b), s_integerFormats[i].format, s_integerFormats[i].value);
        cester_assert_str_equal(expected, b);
        cester_assert_int_eq(strlen(expected), r);
    }
)

// The "0x"/"0b" prefix counts inside a zero-padded field width. The documented
// "%#x" of zero still prints "0x0", and a zero-padded %p has eight digits.

CESTER_TEST(prefixedFormats, test_instance,
    char b[40];

    snprintf(b, sizeof(b), "%#x", 0);
    cester_assert_str_equal("0x0", b);
    snprintf(b, sizeof(b), "%#010x", 0);
    cester_assert_str_equal("0x00000000", b);
    snprintf(b, sizeof(b), "%#02x", 0);
    cester_assert_str_equal("0x0", b);
    snprintf(b, sizeof(b), "%#02b", 0);
    cester_assert_str_equal("0b0", b);
    snprintf(b, sizeof(b), "%0b", 0);
    cester_assert_str_equal("0", b);
    snprintf(b, sizeof(b), "%0*d", 0, 0);
    cester_assert_str_equal("0", b);
    snprintf(b, sizeof(b), "%#010b", 5);
    cester_assert_str_equal("0b00000101", b);
    snprintf(b, sizeof(b), "%.0b", 0);
    cester_assert_str_equal("", b);
    snprintf(b, sizeof(b), "%r", 0);
    cester_assert_str_equal("0th", b);
    snprintf(b, sizeof(b), "%.0r", 0);
    cester_assert_str_equal("0th", b);
    snprintf(b, sizeof(b), "%0r", 0);
    cester_assert_str_equal("0th", b);
    snprintf(b, sizeof(b), "%r", 1);
    cester_assert_str_equal("1st", b);
    snprintf(b, sizeof(b), "%r", 2);
    cester_assert_str_equal("2nd", b);
    snprintf(b, sizeof(b), "%r", 11);
    cester_assert_str_equal("11th", b);
    snprintf(b, sizeof(b), "%p", (void *)0x80010000);
    cester_assert_str_equal("0x80010000", b);
    snprintf(b, sizeof(b), "%p", (void *)0x1234);
    cester_assert_str_equal("  0x1234", b);
    snprintf(b, sizeof(b), "%0p", (void *)0x1234);
    cester_assert_str_equal("0x00001234", b);
)

// "%f" takes a fixed-point value, with a scale of 4096 by default. The values
// here have an exact decimal form, so the expected text is what glibc prints
// for the same number as a double. A precision counts the decimals only.

CESTER_BODY(
    static const struct {
        const char * format;
        int value;
        const char * expected;
    } s_fixedFormats[] = {
        { "%f", 6144, "1.500000" },
        { "%.3f", 6144, "1.500" },
        { "%8.3f", -6144, "  -1.500" },
        { "%-8.3f|", 6144, "1.500   |" },
        { "%08.3f", 0, "0000.000" },
        { "%08.3f", 6144, "0001.500" },
        { "%08.3f", -6144, "-001.500" },
        { "%+08.3f", 6144, "+001.500" },
        { "% 08.3f", 6144, " 001.500" },
        { "%-08.3f|", 6144, "1.500   |" },
        { "%-08.3f|", -6144, "-1.500  |" },
        { "%04.3f", 6144, "1.500" },
        { "%012f", 6144, "00001.500000" },
        { "%02f", 6144, "1.500000" },
        { "%.0f", 8192, "2" },
        { "%.f", -8192, "-2" },
        { "%#.0f", 8192, "2." },
        { "%4.0f", 8192, "   2" },
        { "%04.0f", -8192, "-002" },
    };
)

CESTER_TEST(fixedFormats, test_instance,
    char b[40];

    for (unsigned i = 0; i < sizeof(s_fixedFormats) / sizeof(s_fixedFormats[0]); i++) {
        const char * expected = s_fixedFormats[i].expected;
        int r = snprintf(b, sizeof(b), s_fixedFormats[i].format, s_fixedFormats[i].value);
        cester_assert_str_equal(expected, b);
        cester_assert_int_eq(strlen(expected), r);
    }
)

// The precision of a string counts its characters, however many. A negative one
// is as if there was none.

CESTER_TEST(stringPrecision, test_instance,
    char text[201];
    char b[300];

    for (unsigned i = 0; i < 200; i++) text[i] = 'a' + i % 26;
    text[200] = 0;
    cester_assert_int_eq(5, snprintf(b, sizeof(b), "%.3s|%s", text, "x"));
    cester_assert_str_equal("abc|x", b);
    cester_assert_int_eq(150, snprintf(b, sizeof(b), "%.*s", 150, text));
    cester_assert_int_eq(0, strncmp(b, text, 150));
    cester_assert_int_eq(200, snprintf(b, sizeof(b), "%.300s", text));
    cester_assert_str_equal(text, b);
    cester_assert_int_eq(200, snprintf(b, sizeof(b), "%.*s", -3, text));
    cester_assert_str_equal(text, b);
    cester_assert_int_eq(2, snprintf(b, sizeof(b), "%.*d", -3, 42));
    cester_assert_str_equal("42", b);
)

// A conversion which doesn't exist comes out as a % and its letter, and nothing else.

CESTER_TEST(unknownConversions, test_instance,
    char b[40];

    cester_assert_int_eq(2, snprintf(b, sizeof(b), "%y"));
    cester_assert_str_equal("%y", b);
    cester_assert_int_eq(6, snprintf(b, sizeof(b), "%d %y!", 42));
    cester_assert_str_equal("42 %y!", b);
    cester_assert_int_eq(8, snprintf(b, sizeof(b), "%s %8y!", "abcd"));
    cester_assert_str_equal("abcd %y!", b);
)

// The precision of a character repeats it.

CESTER_TEST(repeatedCharacters, test_instance,
    char b[120];

    cester_assert_int_eq(78, snprintf(b, sizeof(b), "%.78c", '-'));
    for (unsigned i = 0; i < 78; i++) cester_assert_char_eq('-', b[i]);
    cester_assert_int_eq(78, snprintf(b, sizeof(b), "%.78'="));
    for (unsigned i = 0; i < 78; i++) cester_assert_char_eq('=', b[i]);
)
