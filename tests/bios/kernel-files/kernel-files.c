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

#include "common/kernel/openbios.h"
#include "common/psxlibc/device.h"
#include "common/psxlibc/direntry.h"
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

// The file calls and the console output calls, seen from a device the program
// registers with AddDrv: which bytes and arguments reach it, and what its
// answers turn into. Every value is what the retail kernel gives. Needs no
// disc and no memory card.

// clang-format off

CESTER_BODY(
uint32_t bioscall(uint32_t table, uint32_t index, ...);

// What the device saw, and what it answers when s_answer is not 0.
static int s_answer;
static int s_errno;
static int s_calls;
static uint32_t s_flags;
static uint32_t s_unit;
static uint32_t s_count;
static uint32_t s_offset;
static uint32_t s_number;
static int s_action;
static int s_sameFile;
static int s_args[2];
static char s_name[32];
static char s_log[128];
static int s_logged;

static int answer(struct File * file, int good) {
    s_calls++;
    s_flags = file->flags;
    s_unit = file->deviceId;
    s_number = file->fd;
    if (!s_answer) return good;
    file->errno = s_errno;
    return s_answer;
}
static void keepName(const char * name) {
    int i = 0;
    while ((i < 31) && name[i]) {
        s_name[i] = name[i];
        i++;
    }
    s_name[i] = 0;
}
static int devNothing(void) { return 0; }
static int devOpen(struct File * file, const char * name, int mode) {
    keepName(name);
    return answer(file, 0);
}
static int devAction(struct File * file, enum FileAction action) {
    s_action = action;
    s_count = file->count;
    s_offset = file->offset;
    if (action == PSXWRITE) {
        for (uint32_t i = 0; (i < file->count) && (s_logged < 127); i++) s_log[s_logged++] = file->buffer[i];
    } else {
        for (uint32_t i = 0; i < file->count; i++) file->buffer[i] = 'A' + i;
    }
    return answer(file, file->count);
}
static int devTransfer(struct File * file, void * buffer, int size) {
    s_count = size;
    return answer(file, size);
}
static int devClose(struct File * file) { return answer(file, 0); }
static int devIoctl(struct File * file, int request, int arg) {
    s_args[0] = request;
    s_args[1] = arg;
    return answer(file, 0);
}
static int devPath(struct File * file, const char * name) {
    keepName(name);
    return answer(file, 0);
}
static int devRename(struct File * file, const char * name, struct File * newFile, const char * newName) {
    keepName(newName);
    s_sameFile = newFile == file;
    return answer(file, 0);
}
static struct DirEntry * devFirst(struct File * file, const char * name, struct DirEntry * entry) {
    keepName(name);
    return answer(file, 0) ? NULL : entry;
}
static struct DirEntry * devNext(struct File * file, struct DirEntry * entry) { return answer(file, 0) ? NULL : entry; }

static int addDevice(const char * name, uint32_t flags, uint32_t blockSize) {
    // AddDrv keeps a copy.
    struct Device device = {
        .name = name, .flags = flags, .blockSize = blockSize, .desc = "TEST",
        .init = (device_init)devNothing, .open = devOpen, .action = devAction, .close = devClose,
        .ioctl = devIoctl, .read = devTransfer, .write = devTransfer, .erase = devPath,
        .undelete = devPath, .firstFile = devFirst, .nextFile = devNext, .format = devClose,
        .chdir = devPath, .rename = devRename, .deinit = (device_deinit)devNothing, .check = devPath,
    };
    s_answer = 0;
    return B0(0x47, &device);
}
static void removeDevice(const char * name) { B0(0x48, name); }
static void answerWith(int value, int error) {
    s_answer = value;
    s_errno = error;
}
static int lastError(void) { return B0(0x54, 0); }

// Standard output is file 1, the lowest free file once it is closed.
static int captureStart(void) {
    addDevice("rzz", PSXDTTYPE_CHAR, 1);
    B0(0x36, 1);
    int fd = B0(0x32, "rzz:", 2);
    B0(0x3d, '\n');
    s_logged = 0;
    return fd;
}
static void captureStop(void) {
    s_log[s_logged] = 0;
    B0(0x36, 1);
    B0(0x32, "tty00:", 2);
    removeDevice("rzz");
}
static const char * captured(const char * text) {
    captureStart();
    B0(0x3f, text);
    captureStop();
    return s_log;
}

// Which device and which unit a name opens, with one device registered.
static int opens(const char * path, const char * device, uint32_t unit, const char * name) {
    s_unit = 0xffffffff;
    s_name[0] = 1;
    if (addDevice(device, PSXDTTYPE_CHAR, 1) != 1) return 0;
    int fd = B0(0x32, path, 1);
    if (fd >= 0) B0(0x36, fd);
    removeDevice(device);
    if ((fd < 0) || (s_unit != unit)) return 0;
    int i = 0;
    while (name[i] && (name[i] == s_name[i])) i++;
    return name[i] == s_name[i];
}

static char s_buffer[256];

#define A0TABLE ((volatile uint32_t *)0x200)
// The kernel's file table is at the address in the word at 0x140.
static volatile struct File * fileBlock(int fd) { return *(struct File * volatile *)0x140 + fd; }
static int s_aborts;
static uint32_t s_abortCode;
static void countAbort(uint32_t code) {
    s_aborts++;
    s_abortCode = code;
}
static int sameText(const char * a, const char * b) {
    while (*a && (*a == *b)) {
        a++;
        b++;
    }
    return *a == *b;
}
)

CESTER_TEST(console_line_feed_is_two_bytes, test_instance,
    int fd = captureStart();
    B0(0x3d, 'a');
    B0(0x3d, '\n');
    B0(0x3d, '\r');
    A0(0x3c, '\n');
    captureStop();
    cester_assert_int_eq(1, fd);
    cester_assert_str_equal("a\r\n\r\r\n", s_log);
    captureStart();
    A0(0x3e, "b\n");
    A0(0x3f, "%d\n%s", 5, "c\n");
    captureStop();
    cester_assert_str_equal("b\r\n5\r\nc\r\n", s_log);
)

CESTER_TEST(console_one_write_per_byte, test_instance,
    captureStart();
    s_calls = 0;
    B0(0x3f, "ab\n");
    int calls = s_calls;
    uint32_t count = s_count;
    int action = s_action;
    captureStop();
    cester_assert_int_eq(4, calls);
    cester_assert_uint_eq(1, count);
    cester_assert_int_eq(PSXWRITE, action);
)

CESTER_TEST(console_tabs, test_instance,
    cester_assert_str_equal("ab      c", captured("ab\tc"));
    cester_assert_str_equal("1234567 x", captured("1234567\tx"));
    cester_assert_str_equal("12345678        x", captured("12345678\tx"));
    cester_assert_str_equal("                x", captured("\t\tx"));
    cester_assert_str_equal("abc\r\n        x", captured("abc\n\tx"));
)

// Only the printable ASCII characters move the tab column, and only a line
// feed takes it back to 0.
CESTER_TEST(console_tab_column, test_instance,
    cester_assert_str_equal("abc\r     x", captured("abc\r\tx"));
    cester_assert_str_equal("abc\b     x", captured("abc\b\tx"));
    cester_assert_str_equal("\a\a        x", captured("\a\a\tx"));
    cester_assert_str_equal("\x1b[0m     x", captured("\x1b[0m\tx"));
    cester_assert_str_equal("\x7f        x", captured("\x7f\tx"));
    cester_assert_str_equal("\xff        x", captured("\xff\tx"));
    cester_assert_str_equal(" ~      x", captured(" ~\tx"));
)

CESTER_TEST(console_putc_and_write_are_raw, test_instance,
    captureStart();
    int lineFeed = B0(0x3b, '\n', 1);
    int tab = B0(0x3b, '\t', 1);
    int written = B0(0x35, 1, "x\n\t", 3);
    B0(0x3d, 'a');
    B0(0x3d, '\t');
    captureStop();
    cester_assert_int_eq(1, lineFeed);
    cester_assert_int_eq(1, tab);
    cester_assert_int_eq(3, written);
    cester_assert_str_equal("\n\tx\n\ta       ", s_log);
)

CESTER_TEST(console_puts_null_and_empty, test_instance,
    captureStart();
    A0(0x3e, 0);
    A0(0x3e, "");
    captureStop();
    cester_assert_str_equal("<NULL>", s_log);
)

// The unit number is the run of hexadecimal digits right before the colon,
// letters included; without a colon there is none.
CESTER_TEST(device_names, test_instance,
    cester_assert_true(opens("q:x", "q", 0, "x"));
    cester_assert_true(opens("q1:x", "q", 1, "x"));
    cester_assert_true(opens("q10:x", "q", 0x10, "x"));
    cester_assert_true(opens("q1:x:y", "q", 1, "x:y"));
    cester_assert_true(opens(" q1:x", "q", 1, "x"));
    cester_assert_true(opens("q 1:x", "q ", 1, "x"));
    cester_assert_true(opens("q", "q", 0, ""));
    cester_assert_true(opens("q1", "q1", 0, ""));
    cester_assert_true(opens("1:x", "", 1, "x"));
    cester_assert_true(opens("q12345678:x", "q", 0x12345678, "x"));
    cester_assert_true(opens("qg:x", "qg", 0, "x"));
)

CESTER_TEST(device_names_with_hexadecimal_units, test_instance,
    cester_assert_true(opens("q1a:x", "q", 0x1a, "x"));
    cester_assert_true(opens("qF:x", "q", 0xf, "x"));
    cester_assert_true(opens("qa1:x", "q", 0xa1, "x"));
    cester_assert_true(opens("rec:x", "r", 0xec, "x"));
    cester_assert_true(opens("q1z:x", "q1z", 0, "x"));
    cester_assert_true(opens("q12z34:x", "q12z", 0x34, "x"));
)

CESTER_TEST(open_and_close, test_instance,
    int added = addDevice("rzz", PSXDTTYPE_CHAR, 1);
    int fd = B0(0x32, "rzz12:name", 3);
    uint32_t flags = s_flags;
    uint32_t unit = s_unit;
    int closed = B0(0x36, fd);
    int closedAgain = B0(0x36, fd);
    int badHandle = lastError();
    answerWith(-1, 11);
    int failed = B0(0x32, "rzz:q", 1);
    int failedError = lastError();
    answerWith(1, 12);
    int failedPositive = B0(0x32, "rzz:q", 1);
    int positiveError = lastError();
    answerWith(0, 0);
    int again = B0(0x32, "rzz:q", 1);
    answerWith(1, 8);
    int closeFailed = B0(0x36, again);
    int closeError = lastError();
    int closeFailedAgain = B0(0x36, again);
    removeDevice("rzz");
    cester_assert_int_eq(1, added);
    cester_assert_int_eq(2, fd);
    cester_assert_uint_eq(3, flags);
    cester_assert_uint_eq(0x12, unit);
    cester_assert_int_eq(2, closed);
    cester_assert_int_eq(-1, closedAgain);
    cester_assert_int_eq(9, badHandle);
    cester_assert_int_eq(-1, failed);
    cester_assert_int_eq(11, failedError);
    cester_assert_int_eq(-1, failedPositive);
    cester_assert_int_eq(12, positiveError);
    cester_assert_int_eq(2, again);
    cester_assert_int_eq(-1, closeFailed);
    cester_assert_int_eq(8, closeError);
    cester_assert_int_eq(-1, closeFailedAgain);
)

// The number in the file's block is written once the device has agreed; the
// device sees what was there, and nothing else writes it.
CESTER_TEST(file_number, test_instance,
    volatile struct File * file = fileBlock(2);
    uint32_t saved = file->fd;
    addDevice("rzz", PSXDTTYPE_CHAR, 1);
    file->fd = 0x1234;
    B0(0x45, "rzz:q");
    uint32_t erased = file->fd;
    answerWith(-1, 11);
    B0(0x32, "rzz:q", 1);
    uint32_t failed = file->fd;
    answerWith(0, 0);
    int fd = B0(0x32, "rzz:q", 1);
    uint32_t seen = s_number;
    uint32_t opened = file->fd;
    file->fd = 0x1234;
    int closed = B0(0x36, 2);
    file->fd = saved;
    removeDevice("rzz");
    cester_assert_int_eq(2, fd);
    cester_assert_uint_eq(0x1234, erased);
    cester_assert_uint_eq(0x1234, failed);
    cester_assert_uint_eq(0x1234, seen);
    cester_assert_uint_eq(2, opened);
    cester_assert_int_eq(2, closed);
)

// The device is asked first, and with an open mode of 0 the file still counts
// as closed.
CESTER_TEST(open_mode_zero, test_instance,
    addDevice("rzz", PSXDTTYPE_CHAR, 1);
    int fd = B0(0x32, "rzz:q", 0);
    int closed = B0(0x36, fd);
    int error = lastError();
    removeDevice("rzz");
    cester_assert_int_eq(2, fd);
    cester_assert_int_eq(-1, closed);
    cester_assert_int_eq(9, error);
)

// Whence 2 returns the position as it stands, and nothing checks a range.
CESTER_TEST(lseek_modes, test_instance,
    addDevice("rzz", PSXDTTYPE_CHAR, 1);
    int fd = B0(0x32, "rzz:q", 1);
    int set = B0(0x33, fd, 5, 0);
    int forward = B0(0x33, fd, 3, 1);
    int back = B0(0x33, fd, -15, 1);
    int end = B0(0x33, fd, 9, 2);
    B0(0x36, 9);
    int before = lastError();
    int bad = B0(0x33, fd, 9, 3);
    int error = lastError();
    int fileError = B0(0x55, fd);
    B0(0x36, 9);
    int negative = B0(0x33, fd, 9, -1);
    int negativeError = lastError();
    int kept = B0(0x33, fd, 0, 1);
    B0(0x36, fd);
    removeDevice("rzz");
    cester_assert_int_eq(5, set);
    cester_assert_int_eq(8, forward);
    cester_assert_int_eq(-7, back);
    cester_assert_int_eq(-7, end);
    cester_assert_int_eq(9, before);
    cester_assert_int_eq(-1, bad);
    cester_assert_int_eq(22, error);
    cester_assert_int_eq(22, fileError);
    cester_assert_int_eq(-1, negative);
    cester_assert_int_eq(22, negativeError);
    cester_assert_int_eq(-7, kept);
)

CESTER_TEST(read_and_write, test_instance,
    addDevice("rzz", PSXDTTYPE_CHAR, 1);
    int fd = B0(0x32, "rzz:q", 3);
    int got = B0(0x34, fd, s_buffer, 4);
    int readAction = s_action;
    int put = B0(0x35, fd, "abc", 3);
    uint32_t offset = s_offset;
    int writeAction = s_action;
    int position = B0(0x33, fd, 0, 1);
    int nothing = B0(0x34, fd, s_buffer, 0);
    int letter = B0(0x3a, fd);
    int letterPut = B0(0x3b, 'z', fd);
    answerWith(-5, 7);
    int failed = B0(0x34, fd, s_buffer, 4);
    int error = lastError();
    int fileError = B0(0x55, fd);
    answerWith(-1, 5);
    int failedWrite = B0(0x35, fd, s_buffer, 4);
    int writeError = lastError();
    int letterFailed = B0(0x3a, fd);
    int letterPutFailed = B0(0x3b, 'z', fd);
    answerWith(0, 0);
    int after = B0(0x33, fd, 0, 1);
    B0(0x36, fd);
    removeDevice("rzz");
    cester_assert_int_eq(4, got);
    cester_assert_int_eq('A', s_buffer[0]);
    cester_assert_int_eq(PSXREAD, readAction);
    cester_assert_int_eq(3, put);
    cester_assert_uint_eq(4, offset);
    cester_assert_int_eq(PSXWRITE, writeAction);
    cester_assert_int_eq(7, position);
    cester_assert_int_eq(0, nothing);
    cester_assert_int_eq('A', letter);
    cester_assert_int_eq(1, letterPut);
    cester_assert_int_eq(-5, failed);
    cester_assert_int_eq(7, error);
    cester_assert_int_eq(7, fileError);
    cester_assert_int_eq(-1, failedWrite);
    cester_assert_int_eq(5, writeError);
    cester_assert_int_eq(-1, letterFailed);
    cester_assert_int_eq(-1, letterPutFailed);
    cester_assert_int_eq(9, after);
)

// A block device counts in blocks, its position included. A file system device
// moves its own position.
CESTER_TEST(read_and_write_by_device_type, test_instance,
    addDevice("blk", PSXDTTYPE_BLOCK, 128);
    int fd = B0(0x32, "blk:q", 3);
    int got = B0(0x34, fd, s_buffer, 256);
    uint32_t count = s_count;
    int position = B0(0x33, fd, 0, 1);
    s_calls = 0;
    int unaligned = B0(0x34, fd, s_buffer, 128);
    int calls = s_calls;
    B0(0x33, fd, 128, 0);
    int put = B0(0x35, fd, s_buffer, 128);
    int positionAfter = B0(0x33, fd, 0, 1);
    B0(0x36, fd);
    removeDevice("blk");
    cester_assert_int_eq(2, got);
    cester_assert_uint_eq(2, count);
    cester_assert_int_eq(2, position);
    cester_assert_int_eq(-1, unaligned);
    cester_assert_int_eq(0, calls);
    cester_assert_int_eq(1, put);
    cester_assert_int_eq(129, positionAfter);
    addDevice("rfs", PSXDTTYPE_FS, 1);
    fd = B0(0x32, "rfs:q", 3);
    got = B0(0x34, fd, s_buffer, 5);
    put = B0(0x35, fd, s_buffer, 6);
    position = B0(0x33, fd, 0, 1);
    B0(0x36, fd);
    removeDevice("rfs");
    cester_assert_int_eq(5, got);
    cester_assert_int_eq(6, put);
    cester_assert_int_eq(0, position);
)

CESTER_TEST(ioctl, test_instance,
    addDevice("rzz", PSXDTTYPE_CHAR, 1);
    int fd = B0(0x32, "rzz:q", 3);
    int good = B0(0x37, fd, 5, 6);
    int request = s_args[0];
    int arg = s_args[1];
    answerWith(3, 4);
    int positive = B0(0x37, fd, 5, 6);
    answerWith(-1, 6);
    int failed = B0(0x37, fd, 5, 6);
    int error = lastError();
    answerWith(0, 0);
    s_calls = 0;
    int noBlock = B0(0x37, fd, 0x6601, 1);
    int calls = s_calls;
    B0(0x37, fd, 5, 6);
    uint32_t flagsOn = s_flags;
    B0(0x37, fd, 0x6601, 0);
    B0(0x37, fd, 5, 6);
    uint32_t flagsOff = s_flags;
    B0(0x36, fd);
    removeDevice("rzz");
    cester_assert_int_eq(1, good);
    cester_assert_int_eq(5, request);
    cester_assert_int_eq(6, arg);
    cester_assert_int_eq(1, positive);
    cester_assert_int_eq(0, failed);
    cester_assert_int_eq(6, error);
    cester_assert_int_eq(1, noBlock);
    cester_assert_int_eq(0, calls);
    cester_assert_uint_eq(7, flagsOn);
    cester_assert_uint_eq(3, flagsOff);
)

CESTER_TEST(is_a_tty, test_instance,
    addDevice("con", PSXDTTYPE_CHAR | PSXDTTYPE_CONS, 1);
    addDevice("rzz", PSXDTTYPE_CHAR, 1);
    int fd = B0(0x32, "con:q", 3);
    int console = B0(0x39, fd);
    B0(0x36, fd);
    int closed = B0(0x39, fd);
    fd = B0(0x32, "rzz:q", 3);
    int other = B0(0x39, fd);
    B0(0x36, fd);
    removeDevice("con");
    removeDevice("rzz");
    cester_assert_int_eq(1, console);
    cester_assert_int_eq(1, closed);
    cester_assert_int_eq(0, other);
    cester_assert_int_eq(0, B0(0x39, -1));
    cester_assert_int_eq(0, B0(0x39, 16));
)

CESTER_TEST(bad_handles, test_instance,
    static const int handles[] = {-1, 5, 16, 0x7fffffff};
    for (int i = 0; i < 4; i++) {
        int fd = handles[i];
        cester_assert_int_eq(-1, B0(0x33, fd, 0, 0));
        cester_assert_int_eq(9, lastError());
        cester_assert_int_eq(-1, B0(0x34, fd, s_buffer, 1));
        cester_assert_int_eq(-1, B0(0x35, fd, s_buffer, 1));
        cester_assert_int_eq(-1, B0(0x36, fd));
        cester_assert_int_eq(-1, B0(0x37, fd, 0, 0));
        cester_assert_int_eq(-1, B0(0x55, fd));
        cester_assert_int_eq(-1, B0(0x3a, fd));
        cester_assert_int_eq(-1, B0(0x3b, 'a', fd));
        cester_assert_int_eq(9, lastError());
    }
)

// Each of these answers 1 for a 0 from the device, and 0 for anything else.
CESTER_TEST(path_calls, test_instance,
    static const int entries[] = {0x40, 0x41, 0x45, 0x46, 0x59};
    addDevice("rzz", PSXDTTYPE_CHAR, 1);
    for (int i = 0; i < 5; i++) {
        answerWith(0, 0);
        int good = B0(entries[i], "rzz3:pp");
        uint32_t unit = s_unit;
        answerWith(1, 20);
        int positive = B0(entries[i], "rzz3:pp");
        int positiveError = lastError();
        answerWith(-1, 21);
        int negative = B0(entries[i], "rzz3:pp");
        int negativeError = lastError();
        cester_assert_int_eq(1, good);
        cester_assert_uint_eq(3, unit);
        cester_assert_int_eq(0, positive);
        cester_assert_int_eq(20, positiveError);
        cester_assert_int_eq(0, negative);
        cester_assert_int_eq(21, negativeError);
    }
    answerWith(0, 0);
    int renamed = B0(0x44, "rzz1:a", "rzz2:b");
    uint32_t renameUnit = s_unit;
    answerWith(1, 25);
    int notRenamed = B0(0x44, "rzz1:a", "rzz2:b");
    int renameError = lastError();
    removeDevice("rzz");
    cester_assert_int_eq(1, renamed);
    // The driver gets one file for both names, with the unit of the new one.
    cester_assert_int_eq(1, s_sameFile);
    cester_assert_uint_eq(2, renameUnit);
    cester_assert_int_eq(0, notRenamed);
    cester_assert_int_eq(25, renameError);
)

// A second name on another device and one on no device at all give the same
// error. A first name on no device gives another one.
CESTER_TEST(rename_across_devices, test_instance,
    B0(0x36, -1);
    int unknownNew = B0(0x44, "tty:a", "nodevice:b");
    int unknownNewError = lastError();
    B0(0x36, -1);
    int unknownOld = B0(0x44, "nodevice:a", "tty:b");
    int unknownOldError = lastError();
    B0(0x36, -1);
    int across = B0(0x44, "tty:a", "cdrom:b");
    int acrossError = lastError();
    cester_assert_int_eq(0, unknownNew);
    cester_assert_int_eq(18, unknownNewError);
    cester_assert_int_eq(0, unknownOld);
    cester_assert_int_eq(19, unknownOldError);
    cester_assert_int_eq(0, across);
    cester_assert_int_eq(18, acrossError);
)

CESTER_TEST(first_and_next_file, test_instance,
    addDevice("rzz", PSXDTTYPE_CHAR, 1);
    uint32_t first = B0(0x42, "rzz4:f*", s_buffer);
    uint32_t unit = s_unit;
    uint32_t next = B0(0x43, s_buffer);
    B0(0x36, 9);
    // The device's own error stays in the file.
    answerWith(1, 26);
    uint32_t noNext = B0(0x43, s_buffer);
    uint32_t noFirst = B0(0x42, "rzz4:f*", s_buffer);
    int error = lastError();
    answerWith(0, 0);
    int fd = B0(0x32, "rzz:q", 1);
    B0(0x36, fd);
    removeDevice("rzz");
    cester_assert_uint_eq((uint32_t)s_buffer, first);
    cester_assert_uint_eq(4, unit);
    cester_assert_uint_eq((uint32_t)s_buffer, next);
    cester_assert_uint_eq(0, noNext);
    cester_assert_uint_eq(0, noFirst);
    cester_assert_int_eq(9, error);
    cester_assert_int_eq(2, fd);
)

// Sixteen files, the console has two of them. One more is not an error return:
// the kernel gives up through its I/O abort, so this stops at the last one.
CESTER_TEST(fourteen_files, test_instance,
    int fds[14];
    addDevice("rzz", PSXDTTYPE_CHAR, 1);
    for (int i = 0; i < 14; i++) fds[i] = B0(0x32, "rzz:q", 1);
    for (int i = 0; i < 14; i++) B0(0x36, fds[i]);
    removeDevice("rzz");
    for (int i = 0; i < 14; i++) cester_assert_int_eq(i + 2, fds[i]);
)

// With the I/O abort made to return, open fails with error 24.
CESTER_TEST(one_file_too_many, test_instance,
    // _ioabort_raw, or longjmp in the first kernel, which has no A(B4h).
    int slot = A0TABLE[0xb4] ? 0xb2 : 0x14;
    captureStart();
    for (int i = 0; i < 14; i++) B0(0x32, "rzz:q", 1);
    uint32_t saved = A0TABLE[slot];
    s_aborts = 0;
    s_logged = 0;
    A0TABLE[slot] = (uint32_t)countAbort;
    int fd = B0(0x32, "rzz:q", 1);
    int error = lastError();
    A0TABLE[slot] = saved;
    int logged = s_logged;
    for (int i = 0; i < 14; i++) B0(0x36, i + 2);
    s_logged = logged;
    captureStop();
    cester_assert_int_eq(-1, fd);
    cester_assert_int_eq(24, error);
    cester_assert_int_eq(1, s_aborts);
    // The first kernel passes longjmp's buffer first, and prints another text.
    if (slot == 0x14) return;
    cester_assert_uint_eq(1, s_abortCode);
    cester_assert_true(sameText("ioabort exit:out of file descriptors \r\n", s_log));
)

// The number PAD_init2 prints for a type it does not know is its second
// argument.
CESTER_TEST(pad_init2_unknown_type, test_instance,
    captureStart();
    int result = B0(0x15, 5, 1234, 0, 0);
    captureStop();
    cester_assert_int_eq(0, result);
    cester_assert_true(sameText("TYPE : Unknown (1234)  ->  not supported!\r\n", s_log));
)

// Everything up to the colon is the device, and without one the whole path is,
// so a path that lacks it is a long name that nobody has. The retail kernel has
// no room for that: with 60 characters it does not come back.
CESTER_TEST(long_device_names, test_instance,
    static const uint8_t lengths[] = {31, 32, 36, 37, 40, 44, 64, 128, 255};
    static char path[256];
    int count = isOpenBiosPresent() ? 9 : 6;
    int results[9];
    captureStart();
    for (int i = 0; i < count; i++) {
        for (int j = 0; j < lengths[i]; j++) path[j] = 'G' + j % 20;
        path[lengths[i]] = 0;
        results[i] = B0(0x32, path, 1);
    }
    captureStop();
    for (int i = 0; i < count; i++) cester_assert_int_eq(-1, results[i]);
)

// 35 characters, digits included, work in every way. The retail kernel opens the
// device with 36 too, but gives it a unit out of nowhere, and with 37 it finds
// none.
CESTER_TEST(longest_device_names, test_instance,
    static const char name[] = "rzzrzzrzzrzzrzzrzzrzzrzzrzzrzzrzzrzzz";
    captureStart();
    int longest = opens("zrzzrzzrzzrzzrzzrzzrzzrzzrzzrzzrzzz:q", name + 2, 0, "q");
    int withUnit = opens("zzrzzrzzrzzrzzrzzrzzrzzrzzrzzrzzz12:q", name + 4, 0x12, "q");
    int longer = opens("rzzrzzrzzrzzrzzrzzrzzrzzrzzrzzrzzrzzz:q", name, 0, "q");
    captureStop();
    cester_assert_int_eq(37, sizeof(name) - 1);
    cester_assert_int_eq(1, longest);
    cester_assert_int_eq(1, withUnit);
    cester_assert_int_eq(0, longer);
)

// Ten devices, the console, the CD-ROM and the memory cards are three.
CESTER_TEST(device_table, test_instance,
    static const char * const names[] = {"za", "zb", "zg", "zh", "zi", "zj", "zk", "zl"};
    int count = 0;
    while ((count < 8) && (addDevice(names[count], PSXDTTYPE_CHAR, 1) == 1)) count++;
    int removed = 0;
    for (int i = 0; i < count; i++) removed += B0(0x48, names[i]);
    int removedAgain = B0(0x48, names[0]);
    cester_assert_int_eq(7, count);
    cester_assert_int_eq(7, removed);
    cester_assert_int_eq(0, removedAgain);
)
