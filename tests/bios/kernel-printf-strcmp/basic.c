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

#include <stdint.h>

#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
void printfOnStack(uint32_t *stack, const char *format, int value, uint32_t s0, uint32_t registers[2]);

#define PRINTF_CALLER_S0 0x50505050
#define PRINTF_STACK_WORDS 512

// printf with its stack at the end of this one. Every word holds its own
// address before.
static uint32_t s_stack[PRINTF_STACK_WORDS + 4];
static uint32_t s_registers[2];
static void runPrintf(const char *format, int value) {
    for (unsigned i = 0; i < PRINTF_STACK_WORDS + 4; i++) s_stack[i] = (uint32_t)&s_stack[i];
    printfOnStack(&s_stack[PRINTF_STACK_WORDS], format, value, PRINTF_CALLER_S0, s_registers);
}
// The word this many bytes below the stack pointer of the caller.
static uint32_t *below(uint32_t bytes) { return &s_stack[PRINTF_STACK_WORDS] - bytes / 4; }
static unsigned countWritten(uint32_t from, uint32_t to) {
    unsigned written = 0;
    for (uint32_t bytes = from; bytes <= to; bytes += 4) {
        if (*below(bytes) != (uint32_t)below(bytes)) written++;
    }
    return written;
}
)

CESTER_TEST(basicMetaTestKernelPrintf, test_instance,
    ramsyscall_printf("Hello world\n");
    cester_assert_equal(NULL, NULL);
)

CESTER_TEST(basicMetaTestKernelStrCmp, test_instance,
    int r;
    r = syscall_strcmp("A", "B");
    cester_assert_cmp(r, <, 0);
    r = syscall_strcmp("ABC", "ABCD");
    cester_assert_cmp(r, <, 0);
    r = syscall_strcmp("ABCD", "ABCD");
    cester_assert_equal(r, 0);
)

// The Italian Job (USA) keeps its live stack some words below the one it calls
// printf with. It also calls it with its stack in the scratchpad, where what is
// more than 2b0h bytes below is not in the memory.
CESTER_TEST(printfStackLeftAlone, test_instance,
    static const char *const texts[] = {"x", "Loaded, part 1...\n", ""};
    for (unsigned i = 0; i < 3; i++) {
        runPrintf(texts[i], 0);
        cester_assert_uint_eq(0, countWritten(0x28, 0x68));
        cester_assert_uint_eq(0, countWritten(0x2b4, 0x7f0));
    }
)

// What stays at the deep end of the stack: s0 of the retail printf when it has
// written the last character, and the last line feed. That is the caller's s0
// in plain text, 0 in a conversion and -1 after one. Formula 1 (USA) (Rev 1)
// sends these words to the MDEC, right after a printf with a number.
CESTER_TEST(printfDeadStack, test_instance,
    runPrintf("abc", 0);
    cester_assert_uint_eq(PRINTF_CALLER_S0, *below(0x298));
    runPrintf("abc\n", 0);
    cester_assert_uint_eq(PRINTF_CALLER_S0, *below(0x298));
    cester_assert_uint_eq(PRINTF_CALLER_S0, *below(0x2b0));
    runPrintf("abc %d", 5);
    cester_assert_uint_eq(0, *below(0x298));
    runPrintf("Random : %d\n", 5);
    cester_assert_uint_eq(0xffffffff, *below(0x298));
    cester_assert_uint_eq(0xffffffff, *below(0x2b0));
    runPrintf("abc\n%d.", 5);
    cester_assert_uint_eq(0xffffffff, *below(0x298));
    cester_assert_uint_eq(PRINTF_CALLER_S0, *below(0x2b0));
)

CESTER_TEST(printfRegisters, test_instance,
    runPrintf("abc\n", 0);
    cester_assert_uint_eq('2', s_registers[0]);
    cester_assert_uint_eq('+', s_registers[1]);
)
