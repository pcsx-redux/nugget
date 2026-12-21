/*

MIT License

Copyright (c) 2019 PCSX-Redux authors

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

#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*crt0_initFunc)();

extern crt0_initFunc __preinit_array_start[] __attribute__((weak));
extern crt0_initFunc __preinit_array_end[] __attribute__((weak));
extern crt0_initFunc __init_array_start[] __attribute__((weak));
extern crt0_initFunc __init_array_end[] __attribute__((weak));

// Runs the static constructors. For whatever crt0 jumps to, before main.
static __inline__ void crt0_runInitArrays() {
    size_t count, i;

    count = __preinit_array_end - __preinit_array_start;
    for (i = 0; i < count; i++) {
        crt0_initFunc f = __preinit_array_start[i];
        if (f) f();
    }

    count = __init_array_end - __init_array_start;
    for (i = 0; i < count; i++) {
        crt0_initFunc f = __init_array_start[i];
        if (f) f();
    }
}

#ifdef __cplusplus
}
#endif
