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
#include "common/hardware/dma.h"
#include "common/hardware/hwregs.h"
#include "common/hardware/pcsxhw.h"
#include "common/psxlibc/device.h"
#include "common/psxlibc/ioctl.h"
#include "common/psxlibc/setjmp.h"
#include "common/psxlibc/stdio.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

#define A0(i, ...) bioscall(0xa0, i, __VA_ARGS__, 0, 0, 0, 0)
#define B0(i, ...) bioscall(0xb0, i, __VA_ARGS__, 0, 0, 0, 0)
#define C0(i, ...) bioscall(0xc0, i, __VA_ARGS__, 0, 0, 0, 0)

// Calls that the other tests leave out: what printf makes of its formats, the
// console input, the GPU calls, starting a program from a device, exit, and
// some of the calls that set the kernel up. Every value is what the retail
// kernel gives. Needs no disc and no memory card.

// clang-format off

CESTER_BODY(
uint32_t bioscall(uint32_t table, uint32_t index, ...);

// The table of tables at 0x100: pairs of an address and a size in bytes.
struct KernelTable { uint32_t address; uint32_t size; };
#define TABLES ((volatile struct KernelTable *)0x100)
#define FILES ((volatile struct File *)TABLES[8].address)
#define DEVICES ((volatile struct Device *)TABLES[10].address)
#define A0TABLE ((volatile uint32_t *)0x200)

// A console of the test's: what it was sent, and what it is to give.
static char s_written[512];
static int s_length;
static const char * s_input = "";
static int s_reads;
static int s_opens;
static int s_closes;
static int devNothing(void) { return 0; }
static int consoleOpen(struct File * file, const char * name, int mode) {
    s_opens++;
    return 0;
}
static int consoleClose(struct File * file) {
    s_closes++;
    return 0;
}
static int consoleAction(struct File * file, enum FileAction action) {
    if (action == PSXWRITE) {
        for (uint32_t i = 0; (i < file->count) && (s_length < 511); i++) s_written[s_length++] = file->buffer[i];
        return file->count;
    }
    s_reads++;
    // After the text, line feeds, so nothing waits forever.
    *file->buffer = *s_input ? *s_input++ : '\n';
    return 1;
}
#define DEVICE(...) {                                                                                                  \
    .blockSize = 1, .desc = "TEST", .init = (device_init)devNothing, .open = (void *)devNothing,                       \
    .action = (void *)devNothing, .close = (void *)devNothing, .ioctl = (void *)devNothing,                            \
    .read = (void *)devNothing, .write = (void *)devNothing, .erase = (void *)devNothing,                              \
    .undelete = (void *)devNothing, .firstFile = (void *)devNothing, .nextFile = (void *)devNothing,                   \
    .format = (void *)devNothing, .chdir = (void *)devNothing, .rename = (void *)devNothing,                           \
    .deinit = (void *)devNothing, .check = (void *)devNothing, __VA_ARGS__}
static const struct Device s_console = DEVICE(.name = "tty", .flags = PSXDTTYPE_CHAR,
    .open = consoleOpen, .close = consoleClose, .action = consoleAction);

// The device called tty is the console. What was there before, which may be
// how the report leaves the machine, comes back afterwards.
static struct Device s_oldConsole;
static struct File s_oldFiles[2];
static int nameIs(const char * name, const char * other) {
    while (*name && (*name == *other)) {
        name++;
        other++;
    }
    return *name == *other;
}
static void consoleStart(const char * input) {
    for (int i = 0; i < 10; i++) {
        if (DEVICES[i].name && nameIs(DEVICES[i].name, "tty")) s_oldConsole = *(struct Device *)&DEVICES[i];
    }
    for (int i = 0; i < 2; i++) s_oldFiles[i] = *(struct File *)&FILES[i];
    B0(0x48, "tty");
    B0(0x47, &s_console);
    C0(0x13, 0);
    // Tabs count from the last line feed.
    B0(0x3d, '\n');
    s_length = 0;
    s_input = input;
    s_reads = 0;
}
static void consoleStop(void) {
    s_written[s_length] = 0;
    B0(0x48, "tty");
    B0(0x47, &s_oldConsole);
    C0(0x13, 0);
    for (int i = 0; i < 2; i++) FILES[i].flags = s_oldFiles[i].flags;
}

struct Printed { const char * format; uint32_t a; uint32_t b; const char * text; int result; };
static uint32_t string(const char * s) { return (uint32_t)s; }
static void checkPrinted(const struct Printed * cases, int count) {
    for (int i = 0; i < count; i++) {
        consoleStart("");
        int result = A0(0x3f, cases[i].format, cases[i].a, cases[i].b);
        consoleStop();
        // Otherwise the messages would not say which format it was.
        if (!nameIs(cases[i].text, s_written) || (result != cases[i].result)) {
            cester_assert_str_equal(cases[i].format, "gives something else:");
        }
        cester_assert_str_equal(cases[i].text, s_written);
        cester_assert_int_eq(cases[i].result, result);
    }
}
#define PRINTED(...) do {                                                      \
        const struct Printed cases[] = {__VA_ARGS__};                          \
        checkPrinted(cases, sizeof(cases) / sizeof(cases[0]));                 \
    } while (0)
)

// The result counts what the conversions print, and not the text around them.
CESTER_TEST(printf_result, test_instance,
    PRINTED(
        {"abc", 0, 0, "abc", 0},
        {"a%db", 5, 0, "a5b", 1},
        {"%d-%d", 1, 23, "1-23", 3},
        {"%%", 0, 0, "%", 1},
        {"a%%b", 0, 0, "a%b", 1},
        {"%c%c", '\t', '\n', "        \r\n", 2},
    );
)

CESTER_TEST(printf_bases, test_instance,
    PRINTED(
        {"%d", -5, 0, "-5", 2},
        {"%i", 5, 0, "5", 1},
        {"%D", -5, 0, "-5", 2},
        {"%d", 0x80000000, 0, "-2147483648", 11},
        {"%u", 0xffffffff, 0, "4294967295", 10},
        {"%U", 5, 0, "5", 1},
        {"%o", 8, 0, "10", 2},
        {"%O", 8, 0, "10", 2},
        {"%x", 0xdeadbeef, 0, "deadbeef", 8},
        {"%X", 0xdeadbeef, 0, "DEADBEEF", 8},
        {"%p", 0x12ab, 0, "12ab", 4},
        {"%p", 0, 0, "0", 1},
        {"%#p", 0x12ab, 0, "12ab", 4},
        {"%c%c", 'A', 0x141, "AA", 2},
        {"%s", string(NULL), 0, "(null)", 6},
        {"%.2s", string(NULL), 0, "(n", 2},
    );
)

CESTER_TEST(printf_width, test_instance,
    PRINTED(
        {"%5d", 42, 0, "   42", 5},
        {"%-5d|", 42, 0, "42   |", 5},
        {"%05d", 42, 0, "00042", 5},
        {"%05d", -42, 0, "-0042", 5},
        {"%-05d|", 42, 0, "42   |", 5},
        {"%2s", string("hello"), 0, "hello", 5},
        {"%8s", string("hello"), 0, "   hello", 8},
        {"%-8s|", string("hello"), 0, "hello   |", 8},
        {"%08s", string("hello"), 0, "000hello", 8},
        {"%-05s|", string("a"), 0, "a    |", 5},
        {"%5c", 'A', 0, "    A", 5},
        {"%05c", 'A', 0, "0000A", 5},
        {"%-5c|", 'A', 0, "A    |", 5},
        {"%*d", 5, 42, "   42", 5},
        {"%*d|", -5, 42, "42   |", 5},
        {"%0*d", 5, 42, "00042", 5},
        {"%0*d|", -5, 42, "42   |", 5},
        {"%*d", 0x80000000, -5, "-5", 2},
    );
    consoleStart("");
    int wide = A0(0x3f, "%200d", 5);
    consoleStop();
    cester_assert_int_eq(200, wide);
    cester_assert_int_eq(200, s_length);
    cester_assert_int_eq('5', s_written[199]);
)

// The precision of a number is that of all of it: the sign and the 0x count.
// Together with a precision, 0 does not pad with zeros.
CESTER_TEST(printf_precision, test_instance,
    PRINTED(
        {"%.3d", 7, 0, "007", 3},
        {"%.3d", -7, 0, "-07", 3},
        {"%+.3d", 7, 0, "+07", 3},
        {"%5.3d", 7, 0, "  007", 5},
        {"%05.3d", 7, 0, "  007", 5},
        {"%-5.3d|", 7, 0, "007  |", 5},
        {"%.8x", 0xff, 0, "000000ff", 8},
        {"%#.4x", 0xff, 0, "0xff", 4},
        {"%#.6x", 0xff, 0, "0x00ff", 6},
        {"%.0d", 5, 0, "5", 1},
        {"%.0d", 0, 0, "", 0},
        {"%.d", 0, 0, "", 0},
        {"%+.0d", 0, 0, "+", 1},
        {"%5.0d|", 0, 0, "     |", 5},
        {"%.3s", string("hello"), 0, "hel", 3},
        {"%.s", string("hello"), 0, "", 0},
        {"%8.3s", string("hello"), 0, "     hel", 8},
        {"%08.3s", string("hello"), 0, "00000hel", 8},
        {"%.3c", 'A', 0, "A", 1},
        {"%.*d", 3, 7, "007", 3},
        {"%.*d", -3, 7, "7", 1},
        {"%.*d", 0x80000000, -5, "-5", 2},
        {"%08.*d", -1, 5, "00000005", 8},
        {"%.*s", 2, string("hello"), "he", 2},
        {"%.*s", -2, string("hello"), "hello", 5},
    );
    consoleStart("");
    int wide = A0(0x3f, "%.100d", 5);
    consoleStop();
    cester_assert_int_eq(100, wide);
    cester_assert_int_eq(100, s_length);
    cester_assert_int_eq('0', s_written[0]);
)

CESTER_TEST(printf_flags, test_instance,
    PRINTED(
        {"%+d", 7, 0, "+7", 2},
        {"% d", 7, 0, " 7", 2},
        {"%+ d", 7, 0, "+7", 2},
        {"% +d", 7, 0, "+7", 2},
        {"%+05d", 7, 0, "+0007", 5},
        {"%+u", 7, 0, "7", 1},
        {"%+x", 7, 0, "7", 1},
        {"%#x", 0xff, 0, "0xff", 4},
        {"%#X", 0xff, 0, "0XFF", 4},
        {"%#x", 0, 0, "0", 1},
        {"%#08x", 0xff, 0, "0x0000ff", 8},
        {"%#8x", 0xff, 0, "    0xff", 8},
        {"%#-8x|", 0xff, 0, "0xff    |", 8},
        {"%#o", 8, 0, "010", 3},
        {"%#o", 0, 0, "0", 1},
        {"%#.0o", 8, 0, "010", 3},
        {"%#.5o", 8, 0, "00010", 5},
        {"%#d", 5, 0, "5", 1},
    );
)

// Flags, width and precision come in any order.
CESTER_TEST(printf_any_order, test_instance,
    PRINTED(
        {"%5-d|", 3, 0, "3    |", 5},
        {"%5+d", 3, 0, "   +3", 5},
        {"%5#x", 3, 0, "  0x3", 5},
        {"%5#0x", 3, 0, "0x003", 5},
        {"%.5#x", 3, 0, "0x003", 5},
        {"%.-5d|", 3, 0, "3    |", 5},
        {"%5#3x", 3, 0, "0x3", 3},
        {"%.3.5d", 3, 0, "00003", 5},
        {"%.5 d", 3, 0, " 0003", 5},
        {"%h5d", 3, 0, "    3", 5},
        {"%5*d", 3, 4, "  4", 3},
    );
)

// A halfword's sign is extended for every conversion. l wins over h, and so do
// the conversions in capitals but X.
CESTER_TEST(printf_sizes, test_instance,
    PRINTED(
        {"%hd", 0x12345, 0, "9029", 4},
        {"%hi", 0x18000, 0, "-32768", 6},
        {"%hu", 0x18000, 0, "4294934528", 10},
        {"%hx", 0x18000, 0, "ffff8000", 8},
        {"%hX", 0x12345, 0, "2345", 4},
        {"%ho", 0x18000, 0, "37777700000", 11},
        {"%hhx", 0x1ff, 0, "1ff", 3},
        {"%hD", 0x12345, 0, "74565", 5},
        {"%hU", 0x12345, 0, "74565", 5},
        {"%hO", 0x12345, 0, "221505", 6},
        {"%hp", 0x12345, 0, "12345", 5},
        {"%hld", 0x12345, 0, "74565", 5},
        {"%lhd", 0x12345, 0, "74565", 5},
        {"%ld", 0x12345, 0, "74565", 5},
        {"%Ld", 0x12345, 0, "74565", 5},
        {"%hs", string("hello"), 0, "hello", 5},
    );
)

// Another letter is printed as it is, without a width, and takes no argument.
// Nothing comes of a conversion that the string ends in.
CESTER_TEST(printf_unknown_conversions, test_instance,
    PRINTED(
        {"%k", 0, 0, "k", 1},
        {"%5k|", 0, 0, "k|", 1},
        {"%5%", 0, 0, "%", 1},
        {"%y %d", 3, 0, "y 3", 2},
        {"%*k|%d", 4, 5, "k|5", 2},
        {"%b%r%S%z", 0, 0, "brSz", 4},
        {"%f%e%g%a", 0, 0, "fega", 4},
        {"%'a", 0, 0, "'a", 1},
        {"%=5d", 3, 0, "=5d", 1},
        {"%3$d", 3, 0, "$d", 1},
        {"abc%", 0, 0, "abc", 0},
        {"%5", 0, 0, "", 0},
        {"%#", 0, 0, "", 0},
        {"%.", 0, 0, "", 0},
        {"%l", 0, 0, "", 0},
    );
)

CESTER_TEST(printf_stores_the_count, test_instance,
    static uint32_t count;
    uint32_t counts[5];
    static const char * const formats[] = {"%n", "abc%d%n", "%d%d%n", "abc%d%hn", "%d%ln"};
    consoleStart("");
    for (int i = 0; i < 5; i++) {
        count = 0x77777777;
        if (i == 0) A0(0x3f, formats[i], &count);
        if (i == 2) A0(0x3f, formats[i], 1, 23, &count);
        if ((i != 0) && (i != 2)) A0(0x3f, formats[i], 123, &count);
        counts[i] = count;
    }
    consoleStop();
    cester_assert_uint_eq(0, counts[0]);
    cester_assert_uint_eq(3, counts[1]);
    cester_assert_uint_eq(3, counts[2]);
    cester_assert_uint_eq(0x77770003, counts[3]);
    cester_assert_uint_eq(3, counts[4]);
)

CESTER_BODY(
struct Line { const char * typed; const char * echo; const char * line; };
static char s_line[200];
static void checkLines(const struct Line * lines, int count) {
    for (int i = 0; i < count; i++) {
        for (int j = 0; j < 200; j++) s_line[j] = 0x55;
        consoleStart(lines[i].typed);
        uint32_t result = A0(0x3d, s_line);
        consoleStop();
        cester_assert_uint_eq((uint32_t)s_line, result);
        cester_assert_str_equal(lines[i].echo, s_written);
        cester_assert_str_equal(lines[i].line, s_line);
        cester_assert_int_eq(0x55, s_line[strlen(lines[i].line) + 1]);
    }
}
)

CESTER_TEST(gets_edits_the_line, test_instance,
    static const struct Line lines[] = {
        {"abc\n", "abc\r\n", "abc"},
        {"abc\r", "abc\r\n", "abc"},
        {"\n", "\r\n", ""},
        {"a\tb\n", "a b\r\n", "a b"},
        {"ab\bc\n", "ab\b \bc\r\n", "ac"},
        {"ab\x7f" "c\n", "ab\b \bc\r\n", "ac"},
        {"\xe1\xe2\n", "ab\r\n", "ab"},
        {"a\x01\x1b" "b\n", "a\a\ab\r\n", "ab"},
        // 16h takes the next character as it is.
        {"a\x16\x01" "b\n", "a\x01" "b\r\n", "a\x01" "b"},
        {"a\x16\n\n", "a\r\n\r\n", "a\n"},
        {"a\x16\x7f\n", "a\x7f\r\n", "a\x7f"},
        {"a\x16\t\n", "a       \r\n", "a\t"},
    };
    checkLines(lines, 12);
)

// No bell, and nothing to rub out.
CESTER_TEST(gets_backspace_on_an_empty_line, test_instance,
    static const struct Line lines[] = {
        {"\bq\n", "q\r\n", "q"},
        {"\x7fq\n", "q\r\n", "q"},
        {"a\b\b\bq\n", "a\b \bq\r\n", "q"},
    };
    checkLines(lines, 3);
)

CESTER_TEST(gets_takes_125_characters, test_instance,
    static char typed[132];
    static char echo[140];
    static char line[126];
    for (int i = 0; i < 125; i++) typed[i] = echo[i] = line[i] = 'a' + i % 26;
    static const char tail[] = "yz\b!\n";
    static const char tailEcho[] = "\a\a\b \b!\r\n";
    for (int i = 0; i < 6; i++) typed[125 + i] = tail[i];
    for (int i = 0; i < 9; i++) echo[125 + i] = tailEcho[i];
    line[124] = '!';
    struct Line all = {typed, echo, line};
    checkLines(&all, 1);
)

// getchar drops bit 7, getc extends it.
CESTER_TEST(getchar_and_getc, test_instance,
    consoleStart("\xe1q\xe1\x80z");
    int first = B0(0x3c, 0);
    int second = A0(0x3b, 0);
    int third = B0(0x3a, 0);
    int fourth = A0(0x08, 0);
    int fifth = B0(0x3a, 0);
    int reads = s_reads;
    consoleStop();
    cester_assert_int_eq('a', first);
    cester_assert_int_eq('q', second);
    cester_assert_int_eq((int)0xffffffe1, third);
    cester_assert_int_eq(-128, fourth);
    cester_assert_int_eq('z', fifth);
    cester_assert_int_eq(5, reads);
)

CESTER_TEST(standard_files_are_opened_again, test_instance,
    consoleStart("");
    s_opens = 0;
    s_closes = 0;
    C0(0x13, 0);
    int opens = s_opens;
    int closes = s_closes;
    uint32_t in = FILES[0].flags;
    uint32_t out = FILES[1].flags;
    consoleStop();
    cester_assert_int_eq(2, opens);
    cester_assert_int_eq(2, closes);
    cester_assert_uint_eq(1, in);
    cester_assert_uint_eq(2, out);
)

// Redirecting the console to neither of the two devices leaves it without one.
CESTER_TEST(kernel_redirect, test_instance,
    consoleStart("");
    s_opens = 0;
    s_closes = 0;
    C0(0x1b, 2);
    int device = B0(0x59, "tty00:");
    int opens = s_opens;
    int closes = s_closes;
    C0(0x1b, 0);
    int back = B0(0x59, "tty00:");
    uint32_t deviceFlags = FILES[1].deviceFlags;
    uint32_t out = FILES[1].flags;
    int swallowed = B0(0x35, 1, "abc", 3);
    consoleStop();
    cester_assert_int_eq(0, device);
    cester_assert_int_eq(0, opens);
    cester_assert_int_eq(0, closes);
    cester_assert_int_eq(1, back);
    cester_assert_uint_eq(1, deviceFlags);
    cester_assert_uint_eq(2, out);
    cester_assert_int_eq(0, swallowed);
)

CESTER_TEST(print_installed_devices, test_instance,
    consoleStart("");
    B0(0x49, 0);
    consoleStop();
    static const char * const lines[] = {"        tty:    TEST\r\n", "        cdrom:  CD-ROM\r\n", "        bu:     MEMORY CARD\r\n"};
    int length = 0;
    for (int i = 0; i < 3; i++) {
        length += strlen(lines[i]);
        cester_assert_not_null(strstr(s_written, lines[i]));
    }
    cester_assert_int_ge(s_length, length);
)

// The functions are called through the vectors and tables, so a program can
// replace what exit() ends in.
CESTER_BODY(
static struct JmpBuf s_back;
static int s_exitCode;
static int s_exits;
static void onExit(int code) {
    s_exits++;
    s_exitCode = code;
    syscall_longjmp(&s_back, 1);
}
)
CESTER_TEST(exit_closes_every_file, test_instance,
    static uint32_t old;
    static uint32_t flags[3];
    static int counts[2];
    static int second;
    old = A0TABLE[0x3a];
    A0TABLE[0x3a] = (uint32_t)onExit;
    consoleStart("");
    s_exits = 0;
    B0(0x32, "tty00:", 3);
    s_closes = 0;
    s_opens = 0;
    if (syscall_setjmp(&s_back) == 0) A0(0x06, 0x1234);
    counts[0] = s_closes;
    counts[1] = s_opens;
    second = s_exitCode;
    for (int i = 0; i < 3; i++) flags[i] = FILES[i].flags;
    if (syscall_setjmp(&s_back) == 0) B0(0x38, 7);
    A0TABLE[0x3a] = old;
    consoleStop();
    cester_assert_int_eq(3, counts[0]);
    cester_assert_int_eq(0x1234, second);
    cester_assert_int_eq(7, s_exitCode);
    cester_assert_int_eq(2, s_exits);
    // The console is open again.
    cester_assert_uint_eq(1, flags[0]);
    cester_assert_uint_eq(2, flags[1]);
    cester_assert_uint_eq(0, flags[2]);
)

CESTER_BODY(
static uint32_t s_image[64] __attribute__((aligned(16)));
static uint32_t s_list[8] __attribute__((aligned(16)));
static uint32_t s_vram[64];
static void gpuReady(void) { while (!(GPU_STATUS & 0x04000000)); }
static void gpuStart(void) {
    for (int i = 0; i < 64; i++) s_image[i] = 0x00020001 * (i + 1);
    GPU_STATUS = 0;
    gpuReady();
    GPU_DATA = 0xe6000000;
    GPU_DATA = 0xe1000000;
    GPU_DATA = 0x02000000;
    GPU_DATA = 0;
    GPU_DATA = (16 << 16) | 64;
    gpuReady();
}
// An even number of pixels, at most 128.
static void readVram(int x, int y, int w, int h) {
    gpuReady();
    GPU_DATA = 0x01000000;
    GPU_DATA = 0xc0000000;
    GPU_DATA = (y << 16) | x;
    GPU_DATA = (h << 16) | w;
    for (int i = 0; i < w * h / 2; i++) {
        while (!(GPU_STATUS & 0x08000000));
        s_vram[i] = GPU_DATA;
    }
    gpuReady();
}
static int sameAsImage(int words) {
    int same = 0;
    while ((same < words) && (s_vram[same] == s_image[same])) same++;
    return same;
}
static void waitForDma(void) { while (DMA_CTRL[DMA_GPU].CHCR & 0x01000000); }
)

// GPU_dw and gpu_send_dma copy whole words, the second whole blocks of 16. The
// high half of x is ignored.
CESTER_TEST(gpu_dw, test_instance,
    gpuStart();
    uint32_t end = A0(0x46, 0x10002, 1, 4, 2, s_image);
    readVram(2, 1, 4, 2);
    int same = sameAsImage(4);
    readVram(0, 0, 16, 4);
    int others = 0;
    for (int i = 0; i < 32; i++) if (s_vram[i] && ((i < 9) || (i > 10)) && ((i < 17) || (i > 18))) others++;
    // Nothing to send, and the GPU is left waiting for the odd pixel.
    uint32_t odd = A0(0x46, 0, 0, 1, 1, s_image);
    uint32_t waiting = GPU_STATUS;
    GPU_STATUS = 0x01000000;
    cester_assert_int_eq(4, same);
    cester_assert_int_eq(0, others);
    cester_assert_uint_eq((uint32_t)(s_image + 4), end);
    cester_assert_uint_eq(0, odd);
    cester_assert_uint_eq(0, waiting & 0x04000000);
)

CESTER_TEST(gpu_send_dma_and_sync, test_instance,
    gpuStart();
    uint32_t control = DPCR;
    DPCR = 0x07654321;
    uint32_t result = A0(0x47, 16, 2, 16, 2, s_image);
    uint32_t direction = GPU_STATUS & 0x60000000;
    uint32_t enabled = DPCR;
    waitForDma();
    uint32_t mode = DMA_CTRL[DMA_GPU].CHCR;
    int synced = A0(0x4e, 0);
    uint32_t directionAfter = GPU_STATUS & 0x60000000;
    readVram(16, 2, 16, 2);
    int same = sameAsImage(16);
    DPCR = control;
    cester_assert_uint_eq(0x1f801810, result & 0x1fffffff);
    cester_assert_uint_eq(0x40000000, direction);
    cester_assert_uint_eq(0x07654b21, enabled);
    cester_assert_uint_eq(0x201, mode);
    cester_assert_int_eq(0, synced);
    cester_assert_uint_eq(0, directionAfter);
    cester_assert_int_eq(16, same);
)

// gpu_send_dma sends whole blocks of 32 pixels. With a size that is not made of
// them the GPU goes on waiting for the rest, and gpu_sync waits for the GPU: it
// comes back when an interrupt resets the GPU's commands, or never.
CESTER_BODY(
struct Chained { struct Chained * next; void * handler; void * verifier; uint32_t padding; };
static volatile int s_frames;
static volatile uint32_t s_stuckStatus;
static int resetGpuLater(void) {
    if (!(IREG & 1)) return 0;
    IREG = ~1;
    if (++s_frames == 30) {
        s_stuckStatus = GPU_STATUS;
        GPU_STATUS = 0x01000000;
    }
    return 0;
}
)
CESTER_TEST(gpu_sync_waits_for_the_whole_image, test_instance,
    static struct Chained element;
    element.verifier = resetGpuLater;
    gpuStart();
    uint32_t mask = IMASK;
    uint32_t control = DPCR;
    s_frames = 0;
    s_stuckStatus = 0;
    C0(0x02, 0, &element);
    IMASK = mask | 1;
    int enabled = enterCriticalSection();
    leaveCriticalSection();
    A0(0x47, 0, 0, 10, 4, s_image);
    waitForDma();
    int synced = A0(0x4e, 0);
    int frames = s_frames;
    if (!enabled) enterCriticalSection();
    IMASK = mask;
    C0(0x03, 0, &element);
    DPCR = control;
    GPU_STATUS = 0x01000000;
    cester_assert_int_eq(0, synced);
    cester_assert_int_ge(frames, 30);
    // The FIFO is empty, and the GPU busy.
    cester_assert_uint_eq(0x10000000, s_stuckStatus & 0x14000000);
)

CESTER_TEST(gpu_command_words, test_instance,
    static const uint32_t fill[] = {0x02ffffff, 0, 0x00020010, 0xe1000003};
    gpuStart();
    GPU_STATUS = 0x04000002;
    int one = A0(0x49, 0xe1000005);
    gpuReady();
    uint32_t page = GPU_STATUS;
    GPU_STATUS = 0x04000002;
    int none = A0(0x4a, fill, 0);
    int all = A0(0x4a, fill, 4);
    gpuReady();
    uint32_t pageAfter = GPU_STATUS;
    readVram(0, 0, 16, 3);
    int white = 0;
    for (int i = 0; i < 24; i++) white += s_vram[i] == (i < 16 ? 0x7fff7fff : 0);
    cester_assert_int_eq(0, one);
    // Both turn the DMA direction off.
    cester_assert_uint_eq(5, page & 0x6000000f);
    cester_assert_int_eq(0, none);
    cester_assert_int_eq(0, all);
    cester_assert_uint_eq(3, pageAfter & 0x6000000f);
    cester_assert_int_eq(24, white);
)

CESTER_TEST(gpu_control_and_status, test_instance,
    gpuStart();
    uint32_t before = GPU_STATUS;
    A0(0x48, 0x03000000);
    uint32_t on = GPU_STATUS;
    uint32_t read = A0(0x4d, 0);
    A0(0x48, 0x03000001);
    uint32_t off = GPU_STATUS;
    // Bit 31 is the line that is being drawn.
    cester_assert_uint_eq(0x00800000, before & 0x00800000);
    cester_assert_uint_eq(0, on & 0x00800000);
    cester_assert_uint_eq(on & 0x7fffffff, read & 0x7fffffff);
    cester_assert_uint_eq(0x00800000, off & 0x00800000);
)

CESTER_TEST(gpu_linked_list, test_instance,
    gpuStart();
    s_list[0] = 0x03000000 | ((uint32_t)(s_list + 4) & 0xffffff);
    s_list[1] = 0x0200ff00;
    s_list[2] = 0;
    s_list[3] = 0x00020010;
    s_list[4] = 0x01ffffff;
    s_list[5] = 0xe1000007;
    uint32_t control = DPCR;
    uint32_t interrupts = DICR & 0x00ffffff;
    DPCR = 0x07654321;
    DICR = 0x00840000;
    consoleStart("");
    A0(0x4b, s_list);
    waitForDma();
    uint32_t enabled = DPCR;
    uint32_t interruptsAfter = DICR;
    uint32_t mode = DMA_CTRL[DMA_GPU].CHCR;
    uint32_t direction = GPU_STATUS & 0x60000000;
    consoleStop();
    int synced = A0(0x4e, 0);
    uint32_t after = GPU_STATUS;
    readVram(0, 0, 16, 3);
    DPCR = control;
    DICR = interrupts;
    int green = 0;
    for (int i = 0; i < 24; i++) green += s_vram[i] == (i < 16 ? 0x03e003e0 : 0);
    cester_assert_uint_eq(0x07654b21, enabled);
    cester_assert_uint_eq(0, interruptsAfter);
    cester_assert_uint_eq(0x401, mode);
    cester_assert_uint_eq(0x40000000, direction);
    cester_assert_int_eq(0, synced);
    cester_assert_uint_eq(7, after & 0x6000000f);
    cester_assert_int_eq(24, green);
    cester_assert_int_eq(0, strncmp(s_written, "0x01(", 5));
    cester_assert_not_null(strstr(s_written, ")\r\n0x02\r\n0x03\r\n"));
)

// The abort drops a command that is half sent, the interrupt request and the
// DMA direction.
CESTER_TEST(gpu_abort, test_instance,
    gpuStart();
    uint32_t mask = IMASK;
    IMASK = mask & ~2;
    GPU_STATUS = 0x04000002;
    GPU_DATA = 0x1f000000;
    GPU_DATA = 0xa0000000;
    GPU_DATA = 0;
    uint32_t before = GPU_STATUS;
    uint32_t result = A0(0x4c, 0);
    uint32_t after = GPU_STATUS;
    uint32_t mode = DMA_CTRL[DMA_GPU].CHCR;
    IREG = ~2;
    IMASK = mask;
    cester_assert_uint_eq(0x41000000, before & 0x65000000);
    cester_assert_uint_eq(0x1f801814, result & 0x1fffffff);
    cester_assert_uint_eq(0x04000000, after & 0x65000000);
    cester_assert_uint_eq(0x401, mode);
)

CESTER_TEST(random_numbers, test_instance,
    static const uint32_t expected[] = {0x41c6, 0x167e, 0x2781, 0x446b, 0x794b};
    A0(0x30, 1);
    for (int i = 0; i < 5; i++) {
        uint32_t number = A0(0x2f, 0);
        cester_assert_uint_eq(expected[i], number);
    }
    A0(0x30, 0xffffffff);
    uint32_t number = A0(0x2f, 0);
    cester_assert_uint_eq(0x3e39, number);
)

CESTER_TEST(index_and_rindex, test_instance,
    static const char text[] = "abcabc";
    static const int first[] = {0x1c, 0x1e};
    static const int last[] = {0x1d, 0x1f};
    for (int i = 0; i < 2; i++) {
        cester_assert_uint_eq((uint32_t)(text + 1), A0(first[i], text, 'b'));
        cester_assert_uint_eq((uint32_t)(text + 4), A0(last[i], text, 'b'));
        cester_assert_uint_eq((uint32_t)(text + 6), A0(first[i], text, 0));
        cester_assert_uint_eq((uint32_t)(text + 6), A0(last[i], text, 0));
        cester_assert_uint_eq(0, A0(first[i], text, 'z'));
        cester_assert_uint_eq(0, A0(last[i], text, 'z'));
        cester_assert_uint_eq(0, A0(first[i], NULL, 'a'));
        cester_assert_uint_eq(0, A0(last[i], NULL, 'a'));
    }
    cester_assert_uint_eq(5, A0(0x0f, -5));
    cester_assert_uint_eq(0x80000000, A0(0x0f, 0x80000000));
)

// A device with a program on it.
CESTER_BODY(
static uint32_t s_sector[0x800 / 4];
static uint32_t s_body[32];
static uint32_t s_header[20];
static int s_available;
static int s_bodyFails;
static int s_log[16];
static int s_logged;
static char s_opened[64];
static uint32_t s_started[2];
static void logged(int what) { if (s_logged < 16) s_log[s_logged++] = what; }
enum { OPEN = 0x1000, READ = 0x2000, CLOSE = 0x3000, SCAN = 0x4000, FLUSH = 0x5000 };
static int programOpen(struct File * file, const char * name, int mode) {
    logged(OPEN + mode);
    int i = 0;
    while (name[i] && (i < 63)) {
        s_opened[i] = name[i];
        i++;
    }
    s_opened[i] = 0;
    s_reads = 0;
    return 0;
}
static int programRead(struct File * file, void * buffer, int size) {
    logged(READ + size);
    if (s_reads++) {
        for (int i = 0; i < size; i++) ((uint8_t *)buffer)[i] = i;
        return s_bodyFails ? -1 : size;
    }
    int count = size < s_available ? size : s_available;
    for (int i = 0; i < count; i++) ((uint8_t *)buffer)[i] = ((uint8_t *)s_sector)[i];
    return count;
}
static int programClose(struct File * file) {
    logged(CLOSE);
    return 0;
}
static int programIoctl(struct File * file, int request, int arg) {
    logged(SCAN + file->fd);
    return request == PSXFIOCSCAN ? 0 : -1;
}
static const struct Device s_programs = DEVICE(.name = "mem", .flags = PSXDTTYPE_FS, .open = programOpen,
    .read = programRead, .close = programClose, .ioctl = programIoctl);
static uint32_t s_flushCache;
static void onFlushCache(void) {
    logged(FLUSH);
    ((void (*)(void))s_flushCache)();
}
static void program(int argc, char ** argv) {
    s_started[0] = argc;
    s_started[1] = (uint32_t)argv;
    syscall_longjmp(&s_back, 1);
}
static void programsStart(void) {
    B0(0x47, &s_programs);
    s_available = 0x800;
    s_bodyFails = 0;
    s_logged = 0;
    for (int i = 0; i < 0x200; i++) s_sector[i] = 0xa000 + i;
    s_sector[4] = (uint32_t)program;
    s_sector[6] = (uint32_t)s_body;
    s_sector[7] = 0x80;
    s_sector[8] = s_sector[9] = s_sector[10] = s_sector[11] = 0;
    for (int i = 0; i < 20; i++) s_header[i] = 0x5a5a5a5a;
    for (int i = 0; i < 32; i++) s_body[i] = 0;
}
static void programsStop(void) { B0(0x48, "mem"); }
static int logIs(const int * expected, int count) {
    if (s_logged != count) return 0;
    for (int i = 0; i < count; i++) if (s_log[i] != expected[i]) return 0;
    return 1;
}
#define LOG_IS(...) logIs((const int[]){__VA_ARGS__}, sizeof((const int[]){__VA_ARGS__}) / sizeof(int))
)

// 60 bytes of the header, from 10h on.
CESTER_TEST(load_test_and_load, test_instance,
    programsStart();
    int tested = A0(0x41, "mem:a.exe;1", s_header);
    int testedLog = LOG_IS(OPEN + 1, READ + 0x800, CLOSE);
    uint32_t testedBody = s_body[0];
    s_logged = 0;
    int loaded = A0(0x42, "mem:a.exe;1", s_header);
    int loadedLog = LOG_IS(OPEN + 1, READ + 0x800, READ + 0x80, CLOSE);
    programsStop();
    cester_assert_int_eq(1, tested);
    cester_assert_true(testedLog);
    cester_assert_uint_eq(0, testedBody);
    cester_assert_int_eq(1, loaded);
    cester_assert_true(loadedLog);
    cester_assert_uint_eq(0x03020100, s_body[0]);
    cester_assert_uint_eq(0x7f7e7d7c, s_body[31]);
    for (int i = 0; i < 15; i++) cester_assert_uint_eq(s_sector[4 + i], s_header[i]);
    cester_assert_uint_eq(0x5a5a5a5a, s_header[15]);
)

CESTER_TEST(load_errors, test_instance,
    programsStart();
    s_available = 0x7ff;
    int tested = A0(0x41, "mem:a.exe;1", s_header);
    int loaded = A0(0x42, "mem:a.exe;1", s_header);
    int log = LOG_IS(OPEN + 1, READ + 0x800, CLOSE, OPEN + 1, READ + 0x800, CLOSE);
    uint32_t header = s_header[0];
    // Nobody looks at what reading the program itself gives.
    s_available = 0x800;
    s_bodyFails = 1;
    int failed = A0(0x42, "mem:a.exe;1", s_header);
    programsStop();
    cester_assert_int_eq(0, tested);
    cester_assert_int_eq(0, loaded);
    cester_assert_true(log);
    cester_assert_uint_eq(0x5a5a5a5a, header);
    cester_assert_int_eq(1, failed);
)

// Behind the colon the name is turned into capitals, and gets a version if it
// has none. The program starts with 1 and 0, and interrupts on.
CESTER_TEST(load_exec, test_instance,
    static const struct { const char * path; const char * opened; } names[] = {
        {"mem:foo.exe", "FOO.EXE;1"}, {"mem:dir\\foo.exe;2", "DIR\\FOO.EXE;2"},
        {"mem:Foo_1.x;a", "FOO_1.X;A"}, {"mem00:foo.exe;", "FOO.EXE;"}, {"mem:a:b", "A:B;1"}, {"mem:", ";1"},
    };
    static int i;
    for (i = 0; i < 6; i++) {
        static uint32_t sr;
        programsStart();
        s_started[0] = s_started[1] = 9;
        enterCriticalSection();
        if (syscall_setjmp(&s_back) == 0) A0(0x51, names[i].path, 0, 0);
        __asm__ volatile("mfc0 %0, $12\n\tnop" : "=r"(sr));
        int log = LOG_IS(OPEN + 1, READ + 0x800, READ + 0x80, CLOSE);
        programsStop();
        cester_assert_true(log);
        cester_assert_str_equal(names[i].opened, s_opened);
        cester_assert_uint_eq(1, s_started[0]);
        cester_assert_uint_eq(0, s_started[1]);
        cester_assert_uint_eq(0x401, sr & 0x401);
    }
)

// Code that changed behind the back of the cache.
CESTER_TEST(flush_cache, test_instance,
    static uint32_t code[8] __attribute__((aligned(16)));
    volatile uint32_t * uncached = (volatile uint32_t *)((uint32_t)code | 0xa0000000);
    uint32_t bus = HW_U32(0xfffe0130);
    uint32_t before;
    uint32_t after;
    uint32_t low[4];
    for (int i = 0; i < 4; i++) low[i] = ((volatile uint32_t *)0xa0000100)[i];
    __asm__ volatile("mfc0 %0, $12\n\tnop" : "=r"(before));
    int wrong = 0;
    for (int i = 1; i < 5; i++) {
        uncached[0] = 0x03e00008;       // jr $ra
        uncached[1] = 0x24020000 | i;   // li $v0, i
        A0(0x44, 0);
        int result = ((int (*)(void))code)();
        if (result != i) wrong++;
    }
    __asm__ volatile("mfc0 %0, $12\n\tnop" : "=r"(after));
    cester_assert_int_eq(0, wrong);
    cester_assert_uint_eq(before, after);
    cester_assert_uint_eq(bus, HW_U32(0xfffe0130));
    for (int i = 0; i < 4; i++) cester_assert_uint_eq(low[i], ((volatile uint32_t *)0xa0000100)[i]);
)

// Files opened with bit 12 have their device asked before each read and write,
// and by C(16h). The first kernel, on the SCPH-1000, has no A(B4h) and asks
// nothing here. AddDrv flushes the cache, through the A table.
CESTER_TEST(devices_are_scanned, test_instance,
    static char buffer[4];
    s_flushCache = A0TABLE[0x44];
    A0TABLE[0x44] = (uint32_t)onFlushCache;
    s_logged = 0;
    B0(0x47, &s_programs);
    A0TABLE[0x44] = s_flushCache;
    int flushed = LOG_IS(FLUSH);
    int scanned = B0(0x32, "mem:x", 0x1001);
    int plain = B0(0x32, "mem:y", 1);
    s_logged = 0;
    C0(0x16, 0);
    B0(0x34, plain, buffer, 4);
    B0(0x33, plain, 0, 0);
    int log = A0TABLE[0xb4] ? LOG_IS(SCAN + scanned, SCAN + scanned, READ + 4) : LOG_IS(READ + 4);
    B0(0x36, scanned);
    B0(0x36, plain);
    programsStop();
    cester_assert_true(flushed);
    cester_assert_true(log);
)

CESTER_TEST(device_table_full, test_instance,
    static struct Device device;
    device = s_programs;
    int used = 0;
    for (int i = 0; i < 10; i++) used += DEVICES[i].name != 0;
    int added = 0;
    while ((added < 12) && (B0(0x47, &device) == 1)) added++;
    int full = B0(0x47, &device);
    int cdrom = A0(0x96, 0);
    int card = A0(0x97, 0);
    int console = A0(0x99, 0);
    int removed = 0;
    while ((removed < 12) && (B0(0x48, "mem") == 1)) removed++;
    cester_assert_int_eq(10 - used, added);
    cester_assert_int_eq(0, full);
    cester_assert_int_eq(0, cdrom);
    cester_assert_int_eq(0, card);
    cester_assert_int_eq(0, console);
    cester_assert_int_eq(added, removed);
)

// Removes the two devices and adds them, which answers 1.
CESTER_TEST(devices_can_come_back, test_instance,
    int gone[2] = {B0(0x48, "cdrom"), B0(0x48, "bu")};
    int missing = B0(0x59, "cdrom:");
    int back[2] = {A0(0x96, 0), A0(0x97, 0)};
    int found = B0(0x59, "cdrom:");
    for (int i = 0; i < 2; i++) {
        cester_assert_int_eq(1, gone[i]);
        cester_assert_int_eq(1, back[i]);
    }
    cester_assert_int_eq(0, missing);
    cester_assert_int_eq(1, found);
)

// A(98h) adds the serial console, which edits lines, and A(99h) one that does
// nothing.
CESTER_TEST(two_consoles, test_instance,
    int results[2];
    uint32_t flags[2] = {0, 0};
    consoleStart("");
    for (int i = 0; i < 2; i++) {
        B0(0x48, "tty");
        results[i] = A0(0x98 + i, 0);
        for (int j = 0; j < 10; j++) if (DEVICES[j].name && nameIs(DEVICES[j].name, "tty")) flags[i] = DEVICES[j].flags;
    }
    consoleStop();
    cester_assert_int_eq(1, results[0]);
    cester_assert_int_eq(1, results[1]);
    cester_assert_uint_eq(PSXDTTYPE_CHAR | PSXDTTYPE_CONS, flags[0]);
    cester_assert_uint_eq(PSXDTTYPE_CHAR, flags[1]);
)

// The serial console's function gives the number of characters it sent. It waits
// for the port, so only in the emulator, where one that is not there is ready.
// That port also has a character to read all the time, so nothing else here.
CESTER_TEST(serial_console_write, test_instance,
    static struct File file;
    if (!pcsx_present()) return;
    consoleStart("");
    B0(0x48, "tty");
    A0(0x98, 0);
    file.flags = 2;
    file.count = 3;
    file.buffer = "abc";
    int three = A0(0x5d, &file, PSXWRITE);
    consoleStop();
    cester_assert_int_eq(3, three);
)

// The functions of the devices, called directly. No other unit than 0 and 1 of
// the serial console opens.
CESTER_TEST(device_functions, test_instance,
    static struct File file;
    file.errno = 77;
    int cleared = A0(0x6f, &file);
    uint32_t error = file.errno;
    int closed = A0(0x61, &file);
    file.deviceId = 2;
    int opened = A0(0x5c, &file, "", 1);
    uint32_t openError = file.errno;
    int control = A0(0x5e, &file, 0x99, 1);
    uint32_t controlError = file.errno;
    cester_assert_int_eq(0, cleared);
    cester_assert_uint_eq(0, error);
    cester_assert_int_eq(0, closed);
    cester_assert_int_eq(-1, opened);
    cester_assert_uint_eq(6, openError);
    cester_assert_int_eq(-1, control);
    cester_assert_uint_eq(22, controlError);
)

// A(45h) writes the three vectors again.
CESTER_TEST(vectors_are_written_again, test_instance,
    volatile uint32_t * vectors = (volatile uint32_t *)0xa00000a0;
    uint32_t saved[12];
    uint32_t written[12];
    void (*install)(void) = (void (*)(void))A0TABLE[0x45];
    enterCriticalSection();
    for (int i = 0; i < 12; i++) {
        saved[i] = vectors[i];
        vectors[i] = 0x5a5a5a5a;
    }
    install();
    for (int i = 0; i < 12; i++) {
        written[i] = vectors[i];
        vectors[i] = saved[i];
    }
    A0(0x44, 0);
    leaveCriticalSection();
    for (int i = 0; i < 12; i++) cester_assert_uint_ne(0x5a5a5a5a, written[i]);
)

// C(1Ch) copies fourteen entries of the B table into the A table.
CESTER_TEST(adjust_the_a0_table, test_instance,
    volatile uint32_t * b0 = (volatile uint32_t *)B0(0x57, 0);
    uint32_t saved[14];
    int copied = 0;
    enterCriticalSection();
    for (int i = 0; i < 14; i++) {
        saved[i] = A0TABLE[i < 10 ? i : 0x31 + i];
        A0TABLE[i < 10 ? i : 0x31 + i] = 0;
    }
    uint32_t before = A0TABLE[0x0a];
    uint32_t beforePrintf = A0TABLE[0x3f];
    C0(0x1c, 0);
    for (int i = 0; i < 14; i++) copied += A0TABLE[i < 10 ? i : 0x31 + i] == b0[0x32 + i];
    int kept = (A0TABLE[0x0a] == before) && (A0TABLE[0x3f] == beforePrintf);
    for (int i = 0; i < 14; i++) A0TABLE[i < 10 ? i : 0x31 + i] = saved[i];
    leaveCriticalSection();
    cester_assert_int_eq(14, copied);
    cester_assert_true(kept);
)

CESTER_TEST(entries_without_a_function, test_instance,
    static const uint8_t entries[] = {0x57, 0x58, 0x59, 0x5a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x79, 0x7a, 0x7b, 0x7d, 0x7f, 0x80,
        0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x8b, 0x8c, 0x8d, 0x8e, 0x8f, 0xb0, 0xb1, 0xb3};
    // The first kernels have nothing from AFh on.
    int count = A0TABLE[0xb4] ? 32 : 29;
    for (int i = 0; i < count; i++) {
        uint32_t result = A0(entries[i], 1, 2, 3, 4);
        cester_assert_uint_eq(0, result);
    }
)
