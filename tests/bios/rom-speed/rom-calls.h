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

#pragma once

#include <stdint.h>

#include "common/syscalls/syscalls.h"

// The kernel calls that syscalls.h has no wrapper for.
#define ROM_CALL(name, table, number, ret, ...) \
    NUGGET_BIOS_THUNK(rs_##name, table, number) \
    NUGGET_BIOS_EXTERN ret __nugget_bios_rs_##name(__VA_ARGS__);

ROM_CALL(bzero, 0xa0, 0x28, void*, void* dst, uint32_t size)
ROM_CALL(putchar, 0xb0, 0x3d, int, int c)
ROM_CALL(isatty, 0xb0, 0x39, int, int fd)
ROM_CALL(kernelRedirect, 0xc0, 0x1b, int, int tty)
#define RS(name) __nugget_bios_rs_##name
