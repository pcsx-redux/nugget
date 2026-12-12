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

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// Run with nothing serving PCDRV: the probe has to report no host, and get
// back here instead of ending in SystemError. Links common/crt0/args.c, so
// startup ran the same probe and kept the built-in argv.

// clang-format off

CESTER_BODY(
extern char **__crt0_argv;
)

CESTER_TEST(probe_finds_nothing, test_instance,
    cester_assert_int_eq(0, PCprobe());
    cester_assert_int_eq(0, PCprobe());
)

CESTER_TEST(crt0_argv_fallback, test_instance,
    cester_assert_str_equal("PSX.EXE", __crt0_argv[0]);
    cester_assert_ptr_equal(0, __crt0_argv[1]);
)
