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
#include <stdlib.h>

#include "tests/libc/alloc/fuzz.h"

// The heap is small enough to get full.
#define BELOW (64 * 1024)
char memory[BELOW + 512 * 1024] __attribute__((aligned(16)));
__asm__(".globl __heap_start\n.set __heap_start, memory + 64 * 1024\n");
__asm__(".globl __stack_start\n.set __stack_start, memory + (64 + 512) * 1024\n");

int main(int argc, char **argv) {
    unsigned seeds = argc > 1 ? atoi(argv[1]) : 25;
    unsigned steps = argc > 2 ? atoi(argv[2]) : 20000;
    for (unsigned seed = 1; seed <= seeds; seed++) {
        // Halfway through, the heap gets what is below it, in a few parts.
        unsigned part = seed * 2 - seeds - 1;
        const char *error = NULL;
        if ((seed * 2 > seeds) && (part / 2 < 8)) {
            error = alloc_add_regions(seed, (uint8_t *)memory + BELOW - (part / 2 + 1) * BELOW / 8, BELOW / 8);
        }
        if (!error) error = alloc_fuzz(seed, steps);
        if (error) {
            printf("seed %u: %s\n", seed, error);
            return 1;
        }
    }
    return 0;
}
