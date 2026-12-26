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

#include "common/syscalls/syscalls.h"

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

// For what never returns on the retail kernel.
#if PCSX_TESTS
#define CESTER_OPENBIOS_TEST CESTER_TEST
#else
#define CESTER_OPENBIOS_TEST CESTER_SKIP_TEST
#endif

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// The user heap, A(33h) to A(39h), and the kernel heap, B(00h), B(01h) and
// C(08h), over random sequences of calls. Every returned address and all of the
// heap's memory after every call go in a hash. The expected values are what
// retail kernels give. Needs no disc and no memory card.

// clang-format off

CESTER_BODY(
uint32_t bioscall(uint32_t table, uint32_t index, ...);
void bioscallRegisters(uint32_t index, uint32_t registers[6]);

#define TRIALS 24
#define CALLS 40
// Larger than any of the heaps, because a full heap can grow past its end.
#define WORDS 640

static uint32_t s_memory[WORDS];
static uint32_t s_blocks[CALLS + 1];
static uint32_t s_seed;
static uint32_t s_hash;
static int s_kernel;

static uint32_t doMalloc(uint32_t size) {
    return s_kernel ? bioscall(0xb0, 0x00, size, 0, 0, 0, 0) : bioscall(0xa0, 0x33, size, 0, 0, 0, 0);
}
static void doFree(uint32_t block) {
    if (s_kernel) bioscall(0xb0, 0x01, block, 0, 0, 0, 0); else bioscall(0xa0, 0x34, block, 0, 0, 0, 0);
}
static uint32_t doRealloc(uint32_t block, uint32_t size) { return bioscall(0xa0, 0x38, block, size, 0, 0, 0); }
static void doInitHeap(uint32_t size) {
    if (s_kernel) bioscall(0xc0, 0x08, s_memory, size, 0, 0, 0); else bioscall(0xa0, 0x39, s_memory, size, 0, 0, 0);
}

static uint32_t randomBelow(uint32_t n) {
    s_seed ^= s_seed << 13;
    s_seed ^= s_seed >> 17;
    s_seed ^= s_seed << 5;
    return (s_seed >> 3) % n;
}

static void mix(uint32_t value) { s_hash = (((s_hash << 5) | (s_hash >> 27)) ^ value) * 0x01000193; }

static void mixMemory(void) {
    for (int i = 0; i < WORDS; i++) mix(s_memory[i]);
}

// Addresses count from the start of the memory. The failures are -1 and 0.
static void mixResult(uint32_t block) {
    mix(((block == 0) || (block == 0xffffffff)) ? block : block - (uint32_t)s_memory);
}

// What was in memory before shows where the kernel reads past the headers. The
// words look like free blocks in every other trial.
static void startHeap(int trial, uint32_t size) {
    for (int i = 0; i < WORDS; i++) s_memory[i] = 0xa0000000 + i * 4 + (trial & 1);
    doInitHeap(size);
    mixMemory();
}

// With reallocs set, a trial ends at its first realloc, which can break the heap.
static uint32_t runTrials(const char *name, uint32_t size, int oddSizes, int reallocs) {
    uint32_t total = 0;
    for (int trial = 0; trial < TRIALS; trial++) {
        s_seed = 0x1234567 * (trial + 1);
        s_hash = 0;
        startHeap(trial, size - (oddSizes ? randomBelow(12) : 0));
        int count = 0;
        for (int call = 0; call < CALLS; call++) {
            uint32_t choice = randomBelow(100);
            uint32_t pick = randomBelow(count ? count : 1);
            uint32_t wanted = randomBelow((trial & 2) ? 24 : 90);
            if (count && (choice < 45)) {
                doFree(s_blocks[pick]);
                s_blocks[pick] = s_blocks[--count];
            } else if (count && reallocs && (choice < 55)) {
                mixResult(doRealloc(s_blocks[pick], wanted + 1));
                mixMemory();
                break;
            } else {
                uint32_t block = doMalloc(wanted);
                mixResult(block);
                if ((block != 0) && (block != 0xffffffff)) s_blocks[count++] = block;
            }
            mixMemory();
        }
        ramsyscall_printf("%s %2d: %08x\n", name, trial, s_hash);
        total = (((total << 5) | (total >> 27)) ^ s_hash) * 0x01000193;
    }
    return total;
}
)

// 384 bytes, so that the heap is full in many of the trials.
CESTER_TEST(userHeap, test_instance,
    s_kernel = 0;
    cester_assert_uint_eq(0xfcb979d1, runTrials("user", 384, 0, 0));
)

CESTER_TEST(userHeapOddSizes, test_instance,
    s_kernel = 0;
    cester_assert_uint_eq(0xc0b09a17, runTrials("odd", 384, 1, 0));
)

// Room for everything: a realloc that finds a full heap crashes the kernel.
CESTER_TEST(userHeapRealloc, test_instance,
    s_kernel = 0;
    cester_assert_uint_eq(0x91cdaa66, runTrials("realloc", 2400, 0, 1));
)

// Heaps of a few bytes, which malloc runs past the end of, with every sequence
// of four calls out of three sizes.
CESTER_TEST(tinyHeaps, test_instance,
    s_kernel = 0;
    s_hash = 0;
    for (int trial = 0; trial < 405; trial++) {
        startHeap(trial, (trial / 81) * 4);
        for (int call = 0, sequence = trial; call < 4; call++, sequence /= 3) {
            mixResult(doMalloc((sequence % 3) * 6));
            mixMemory();
        }
    }
    cester_assert_uint_eq(0xeb024ef5, s_hash);
)

// What InitHeap, malloc and free leave in the registers. International Moto X
// (Europe) calls a function without setting the v1 it uses as a size, right
// after malloc, and so gives it the 1 malloc has left.
CESTER_TEST(registers, test_instance,
    const uint32_t memory = (uint32_t)s_memory;
    // The function, a0, a1, then v0, v1, a0, a1, a2 after the call. Before it v0
    // is 0x4444, v1 0x5555, a2 0x2222 and a3 0x3333.
    const uint32_t calls[][8] = {
        {0x39, memory, 256, 0x4444, 0x5555, memory, 256, 0x2222},
        {0x33, 20, 0x1111, memory + 4, 1, 21, 20, 20},
        {0x33, 7, 0x1111, memory + 28, 1, 9, 8, 8},
        {0x34, memory + 4, 0x1111, 0x4444, 0x5555, memory + 4, 0x1111, 0x2222},
        {0x33, 8, 0x1111, memory + 4, 1, 21, 0x1111, 0x2222},
        {0x33, 0, 0x1111, memory + 16, 1, 9, 0x1111, 0x2222},
        {0x33, 1000, 0x1111, 0xffffffff, 0xffffffff, memory + 40, 256, 0x2222},
    };
    for (unsigned i = 0; i < sizeof(calls) / sizeof(calls[0]); i++) {
        uint32_t registers[6] = {0x4444, 0x5555, calls[i][1], calls[i][2], 0x2222, 0x3333};
        bioscallRegisters(calls[i][0], registers);
        for (unsigned j = 0; j < 5; j++) cester_assert_uint_eq(calls[i][3 + j], registers[j]);
        cester_assert_uint_eq(0x3333, registers[5]);
    }
)

// A malloc that does not fit in an empty heap makes the heap one word shorter.
// The kernel's own heap is gone from here on.
CESTER_TEST(firstMallocTooBig, test_instance,
    uint32_t results[2];
    for (s_kernel = 0; s_kernel < 2; s_kernel++) {
        s_hash = 0;
        for (int trial = 0; trial < 6; trial++) {
            startHeap(trial, 56);
            for (int failure = 0; failure < trial; failure++) mixResult(doMalloc(60));
            mixResult(doMalloc(44));
            mixResult(doMalloc(8));
            mixResult(doMalloc(8));
            mixMemory();
        }
        results[s_kernel] = s_hash;
    }
    cester_assert_uint_eq(0x61c9a07f, results[0]);
    cester_assert_uint_eq(0x61c9a07f, results[1]);
)

// realloc of the last block, by how many words are left behind it, and what
// malloc does afterwards.
CESTER_TEST(reallocAtTheEnd, test_instance,
    s_kernel = 0;
    s_hash = 0;
    for (int left = 0; left <= 12; left++) {
        for (uint32_t more = 1; more <= 17; more += 4) {
            startHeap(left, 96);
            uint32_t first = doMalloc((21 - left) * 4);
            uint32_t last = doMalloc(4);
            doFree(first);
            mixResult(doRealloc(last, 4 + more));
            mixMemory();
            mixResult(doMalloc(4));
            mixResult(doMalloc(20));
            mixMemory();
            // Too big for the space of the first block, so malloc adds it at the
            // end. One word less than what is left, because the kernel never
            // returns if this fills the heap.
            if (left >= 9) mixResult(doMalloc((left - 2) * 4));
            mixMemory();
        }
    }
    cester_assert_uint_eq(0x13600c9a, s_hash);
)

// A free block followed by a header that makes the sum of both sizes the same
// as before. The retail kernel merges the two forever.
CESTER_OPENBIOS_TEST(damagedHeader, test_instance,
    s_kernel = 0;
    startHeap(0, 256);
    uint32_t first = doMalloc(8);
    uint32_t second = doMalloc(8);
    // The search starts at the last block, then goes back to the first.
    doMalloc(8);
    doFree(first);
    ((uint32_t *)second)[-1] = 0xfffffffd;
    cester_assert_uint_eq(0, doMalloc(16));
)

// What it returns is whatever was in the register, but the block is free.
CESTER_TEST(reallocToNothing, test_instance,
    s_kernel = 0;
    startHeap(0, 384);
    uint32_t block = doMalloc(40);
    doRealloc(block, 0);
    cester_assert_uint_eq(41, s_memory[0]);
    cester_assert_uint_eq(block, doMalloc(40));
)

// calloc clears what it returns, and nothing else.
CESTER_TEST(callocClears, test_instance,
    s_kernel = 0;
    s_hash = 0;
    startHeap(0, 384);
    mixResult(bioscall(0xa0, 0x37, 3, 5, 0, 0, 0));
    mixMemory();
    mixResult(bioscall(0xa0, 0x37, 4, 4, 0, 0, 0));
    mixMemory();
    cester_assert_uint_eq(0x58085a11, s_hash);
)

// The table of tables at 0x100. The kernel allocates them from its heap, at
// 0xa000e000: handlers, events, processes, and threads.
CESTER_TEST(kernelTables, test_instance,
    volatile uint32_t *tables = (volatile uint32_t *)0x100;
    cester_assert_uint_eq(0xa000e004, tables[0]);
    cester_assert_uint_eq(0xa000e028, tables[8]);
    cester_assert_uint_eq(0xa000e02c + tables[9], tables[2]);
    cester_assert_uint_eq(tables[2] + tables[3] + 4, tables[4]);
    // The devices: ten of them, and the size in bytes like the others.
    cester_assert_uint_eq(10 * 0x50, tables[21]);
)

CESTER_TEST(kernelHeap, test_instance,
    s_kernel = 1;
    cester_assert_uint_eq(0xfcb979d1, runTrials("kernel", 384, 0, 0));
)
