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

#pragma once

#include <stdint.h>

#include "common/psxlibc/psxexe.h"

// One sector, and the header of the boot executable right behind it: programs find
// their first sector at $s0 - 2048. The terminator of a SYSTEM.CNF that fills the
// sector goes there too, before the header is loaded.
#define READ_BUFFER_SIZE 2048
extern uint8_t g_readBuffer[READ_BUFFER_SIZE + sizeof(struct psxExeHeader)] __attribute__((aligned(4)));
// That header, at its address in KSEG1, where the retail kernels have it.
#define g_exeHeader ((struct psxExeHeader *)((uintptr_t) & g_readBuffer[READ_BUFFER_SIZE] | 0xa0000000))
