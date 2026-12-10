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

#include "common/kernel/pcdrv-probe.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// Run with -pcdrv -guestarg hello -guestarg "two words", and without -pcdrvnet.
// Links common/crt0/args.c, so main got its arguments from args:// as well.

// clang-format off

CESTER_BODY(
static int same(const char *a, const char *b, int n) {
    for (int i = 0; i < n; i++) {
        if (a[i] != b[i]) return 0;
    }
    return 1;
}

static int contains(const char *text, int size, const char *line) {
    int n = 0;
    while (line[n]) n++;
    for (int i = 0; i + n <= size; i++) {
        if (same(text + i, line, n)) return 1;
    }
    return 0;
}
)


CESTER_BODY(
extern char **__crt0_argv;
)

CESTER_TEST(probe_finds_host, test_instance,
    cester_assert_int_eq(1, PCprobe());
)

CESTER_TEST(crt0_argv, test_instance,
    cester_assert_str_equal("pcdrv-args.ps-exe", __crt0_argv[0]);
    cester_assert_str_equal("hello", __crt0_argv[1]);
    cester_assert_str_equal("two words", __crt0_argv[2]);
    cester_assert_ptr_equal(0, __crt0_argv[3]);
)

CESTER_TEST(args_contents, test_instance,
    static const char expected[] = "pcdrv-args.ps-exe\0hello\0two words";
    char buf[64];
    int fd, r;

    cester_assert_int_eq(0, PCinit());
    fd = PCopen("args://", 0, 0);
    cester_assert_int_ge(fd, 0);
    r = PCread(fd, buf, sizeof(buf));
    cester_assert_int_eq(sizeof(expected), r);
    cester_assert_int_eq(1, same(buf, expected, sizeof(expected)));
    r = PCread(fd, buf, sizeof(buf));
    cester_assert_int_eq(0, r);
    cester_assert_int_eq(0, PCclose(fd));
)

CESTER_TEST(args_seek_and_refusals, test_instance,
    char buf[8];
    int fd, r;

    cester_assert_int_eq(0, PCinit());
    fd = PCopen("args://", 0, 0);
    cester_assert_int_ge(fd, 0);
    cester_assert_int_eq(34, PClseek(fd, 0, PCDRV_SEEK_END));
    cester_assert_int_eq(18, PClseek(fd, 18, PCDRV_SEEK_SET));
    r = PCread(fd, buf, 5);
    cester_assert_int_eq(5, r);
    cester_assert_int_eq(1, same(buf, "hello", 5));
    cester_assert_int_eq(-1, PCwrite(fd, buf, 1));
    cester_assert_int_eq(0, PCclose(fd));

    cester_assert_int_eq(-1, PCcreat("args://", 0));
    cester_assert_int_eq(-1, PCopen("args://x", 0, 0));
)

CESTER_TEST(about_contents, test_instance,
    char buf[256];
    int fd, r;

    cester_assert_int_eq(0, PCinit());
    fd = PCopen("about://", 0, 0);
    cester_assert_int_ge(fd, 0);
    r = PCread(fd, buf, sizeof(buf));
    cester_assert_int_gt(r, 0);
    cester_assert_int_eq(1, same(buf, "host=pcsx-redux\n", 16));
    cester_assert_int_eq(1, contains(buf, r, "\nversion="));
    cester_assert_int_eq(1, contains(buf, r, "\nfiles=1\n"));
    cester_assert_int_eq(1, contains(buf, r, "\nschemes=about args\n"));
    cester_assert_int_eq(1, contains(buf, r, "\nprobe=\n"));
    cester_assert_int_eq(0, PCread(fd, buf, sizeof(buf)));
    cester_assert_int_eq(-1, PCwrite(fd, buf, 1));
    cester_assert_int_eq(0, PCclose(fd));
)
