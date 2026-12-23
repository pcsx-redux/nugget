/*

MIT License

Copyright (c) 2021 PCSX-Redux authors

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

#include "common/kernel/pcdrv.h"

#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_TEST(pcdrv, test_instance,
    int r, fd;

    r = PCinit();
    cester_assert_int_eq(0, r);

    fd = PCcreat("testfile", 0);
    cester_assert_cmp(fd, >=, 0);

    static const char data[] = "Hello from pcdrv";
    r = PCwrite(fd, data, sizeof(data));
    cester_assert_int_eq(sizeof(data), r);

    r = PCclose(fd);
    cester_assert_int_eq(0, r);

    fd = PCopen("testfile", 0, 0);
    cester_assert_cmp(fd, >=, 0);

    char buf[sizeof(data)];
    r = PCread(fd, buf, sizeof(data));
    cester_assert_int_eq(sizeof(data), r);

    r = PCclose(fd);
    cester_assert_int_eq(0, r);

    for (unsigned i = 0; i < sizeof(buf); i++) {
        cester_assert_char_eq(data[i], buf[i]);
    }
)

// The offset is a signed int: a seek before the start fails without taking the emulator
// down, and a negative SEEK_CUR goes backwards. Read-only and read-write opens both, as
// only the second moves the write pointer too.
CESTER_TEST(pcdrv_lseek, test_instance,
    int r, fd;

    r = PCinit();
    cester_assert_int_eq(0, r);

    fd = PCcreat("seekfile", 0);
    cester_assert_cmp(fd, >=, 0);
    static const char data[] = "0123456789";
    r = PCwrite(fd, data, sizeof(data));
    cester_assert_int_eq(sizeof(data), r);
    r = PCclose(fd);
    cester_assert_int_eq(0, r);

    for (int mode = 0; mode <= 2; mode += 2) {
        fd = PCopen("seekfile", 0, mode);
        cester_assert_cmp(fd, >=, 0);

        r = PClseek(fd, -1, PCDRV_SEEK_SET);
        cester_assert_int_eq(-1, r);

        r = PClseek(fd, 4, PCDRV_SEEK_SET);
        cester_assert_int_eq(4, r);
        r = PClseek(fd, -2, PCDRV_SEEK_CUR);
        cester_assert_int_eq(2, r);

        char c = 0;
        r = PCread(fd, &c, 1);
        cester_assert_int_eq(1, r);
        cester_assert_char_eq('2', c);

        r = PCclose(fd);
        cester_assert_int_eq(0, r);
    }
)

// Names and buffers that exist only for the host to read: each is filled right
// before its call and never touched again, so the call itself has to count as
// a use of what they point to.

CESTER_BODY(
    static __attribute__((noinline)) int creatFromStack(char letter) {
        char name[8];
        name[0] = 's';
        name[1] = 't';
        name[2] = 'k';
        name[3] = letter;
        name[4] = 0;
        return PCcreat(name, 0);
    }
    static __attribute__((noinline)) int openFromStack(char letter) {
        char name[8];
        name[0] = 's';
        name[1] = 't';
        name[2] = 'k';
        name[3] = letter;
        name[4] = 0;
        return PCopen(name, 0, 0);
    }
    static __attribute__((noinline)) int writeFromStack(int fd, char letter) {
        char data[4];
        data[0] = letter;
        data[1] = 'B';
        data[2] = 'C';
        data[3] = 'D';
        return PCwrite(fd, data, sizeof(data));
    }
    static __attribute__((noinline)) void dirtyStack(void) {
        volatile char junk[64];
        for (unsigned i = 0; i < sizeof(junk); i++) junk[i] = '?';
    }
)

CESTER_TEST(pcdrv_creat_name_on_stack, test_instance,
    int r, fd;

    r = PCinit();
    cester_assert_int_eq(0, r);

    dirtyStack();
    fd = creatFromStack('1');
    cester_assert_cmp(fd, >=, 0);
    r = PCclose(fd);
    cester_assert_int_eq(0, r);

    fd = PCopen("stk1", 0, 0);
    cester_assert_cmp(fd, >=, 0);
    r = PCclose(fd);
    cester_assert_int_eq(0, r);
)

CESTER_TEST(pcdrv_open_name_on_stack, test_instance,
    int r, fd;

    r = PCinit();
    cester_assert_int_eq(0, r);

    fd = PCcreat("stk2", 0);
    cester_assert_cmp(fd, >=, 0);
    r = PCclose(fd);
    cester_assert_int_eq(0, r);

    dirtyStack();
    fd = openFromStack('2');
    cester_assert_cmp(fd, >=, 0);
    r = PCclose(fd);
    cester_assert_int_eq(0, r);
)

CESTER_TEST(pcdrv_write_buffer_on_stack, test_instance,
    int r, fd;
    char buf[4] = { 0, 0, 0, 0 };

    r = PCinit();
    cester_assert_int_eq(0, r);

    fd = PCcreat("stk3", 0);
    cester_assert_cmp(fd, >=, 0);
    dirtyStack();
    r = writeFromStack(fd, 'A');
    cester_assert_int_eq(4, r);
    r = PCclose(fd);
    cester_assert_int_eq(0, r);

    fd = PCopen("stk3", 0, 0);
    cester_assert_cmp(fd, >=, 0);
    r = PCread(fd, buf, sizeof(buf));
    cester_assert_int_eq(4, r);
    r = PCclose(fd);
    cester_assert_int_eq(0, r);
    cester_assert_char_eq('A', buf[0]);
    cester_assert_char_eq('B', buf[1]);
    cester_assert_char_eq('C', buf[2]);
    cester_assert_char_eq('D', buf[3]);
)
