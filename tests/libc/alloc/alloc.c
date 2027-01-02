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

#include "common/libc/alloc.h"

#include <stddef.h>
#include <stdint.h>

#include "common/hardware/counters.h"
#include "common/syscalls/syscalls.h"
#include "fuzz.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// cester has its own malloc and free, so these tests call the allocator by its
// real names.
// clang-format off

CESTER_BODY(
    #define BLOCKS 4096
    #define SAMPLES 64
    static void *s_blocks[BLOCKS];

    // The time of 64 calls to free all over the heap, out of order, then of 64 calls to
    // malloc for a size that no hole has, in units of 8 cycles. The counter
    // wraps after 65536 units, so each call is timed alone.
    static uint32_t s_freeTime;
    static uint32_t s_mallocTime;
    static void measure(unsigned first) {
        void *blocks[SAMPLES];
        s_freeTime = s_mallocTime = 0;
        int wasEnabled = enterCriticalSection();
        COUNTERS[2].mode = 0x200;
        for (unsigned i = 0; i < SAMPLES; i++) {
            uint16_t start = COUNTERS[2].value;
            libc_free(s_blocks[first + (i * 37 % SAMPLES) * (BLOCKS / SAMPLES)]);
            s_freeTime += (uint16_t)(COUNTERS[2].value - start);
        }
        for (unsigned i = 0; i < SAMPLES; i++) {
            uint16_t start = COUNTERS[2].value;
            blocks[i] = libc_malloc(100);
            s_mallocTime += (uint16_t)(COUNTERS[2].value - start);
        }
        if (wasEnabled) leaveCriticalSection();
        for (unsigned i = 0; i < SAMPLES; i++) {
            libc_free(blocks[i]);
            s_blocks[first + i * (BLOCKS / SAMPLES)] = libc_malloc(24);
        }
    }
)

CESTER_TEST(edgeCases, test_instance,
    void *a = libc_malloc(0);
    void *b = libc_malloc(0);
    cester_assert_not_null(a);
    cester_assert_not_null(b);
    cester_assert_ptr_not_equal(a, b);
    libc_free(NULL);
    cester_assert_null(libc_realloc(a, 0));
    cester_assert_null(libc_malloc(0x00800000));
    for (unsigned size = 1; size <= 32; size++) {
        if (libc_malloc(-size) || libc_realloc(b, -size)) cester_assert_uint_eq(0, size);
    }
    void *c = libc_realloc(NULL, 1000);
    cester_assert_not_null(c);
    cester_assert_uint_eq(0, (uintptr_t)c & 7);
    for (unsigned size = 999; size > 0; size--) {
        if (libc_realloc(c, size) != c) cester_assert_uint_eq(0, size);
    }
    libc_free(b);
    libc_free(c);
)

CESTER_TEST(fuzz, test_instance,
    const char *error = alloc_fuzz(1, 5000);
    if (error) ramsyscall_printf("fuzz: %s\n", error);
    cester_assert_null((void *)error);
)

// Memory of the program, below its heap.
CESTER_TEST(addRegions, test_instance,
    static uint8_t memory[16384];
    const char *error = alloc_add_regions(1, memory, sizeof(memory));
    if (!error) error = alloc_fuzz(2, 5000);
    if (error) ramsyscall_printf("addRegions: %s\n", error);
    cester_assert_null((void *)error);
)

// A thousand small holes must not make the calls much slower. They still are
// when malloc has to choose among many large ones, over 256 bytes.
CESTER_TEST(manyHoles, test_instance,
    for (unsigned i = 0; i < BLOCKS; i++) s_blocks[i] = libc_malloc(24);
    cester_assert_not_null(s_blocks[BLOCKS - 1]);
    // The first call fills the caches.
    measure(2);
    measure(2);
    uint32_t freeTime = s_freeTime;
    uint32_t mallocTime = s_mallocTime;
    for (unsigned i = 0; i < BLOCKS; i += 4) libc_free(s_blocks[i]);
    unsigned holes = alloc_holes();
    measure(2);
    ramsyscall_printf("64 frees: %d cycles, with %d holes: %d\n", freeTime * 8, holes, s_freeTime * 8);
    ramsyscall_printf("64 mallocs: %d cycles, with %d holes: %d\n", mallocTime * 8, holes, s_mallocTime * 8);
    cester_assert_uint_gt(holes, 1000);
    // At most 1500 cycles a call, in units of 8.
    cester_assert_uint_lt(freeTime, SAMPLES * 1500 / 8);
    cester_assert_uint_lt(mallocTime, SAMPLES * 1500 / 8);
    cester_assert_uint_lt(s_freeTime, SAMPLES * 1500 / 8);
    cester_assert_uint_lt(s_mallocTime, SAMPLES * 1500 / 8);
    for (unsigned i = 0; i < BLOCKS; i++) {
        if (i % 4) libc_free(s_blocks[i]);
    }
)
