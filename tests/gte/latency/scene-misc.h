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

// Scene, opcodes and canaries for the misc family, shared by
// tests/gte/latency-misc/gte-latency-misc.c and tests/gte/write-to-use/gwu-misc.c.

#include "gte-latency-common.h"

// clang-format off

// AVSZ3/AVSZ4: average of SZ FIFO entries weighted by ZSF3/ZSF4.
// GPF/GPL: blend MAC1/2/3 (or zero) with IR1/2/3 weighted by IR0.
static inline void scene_setup(void) {
    cop2_putc(29, 0x0400);   // ZSF3 = 0x400 (1/4 in 1.12)
    cop2_putc(30, 0x0400);   // ZSF4

    // SZ FIFO (4-deep). AVSZ3 sums SZ1+SZ2+SZ3, AVSZ4 sums SZ0+SZ1+SZ2+SZ3.
    cop2_put(16, 100);   // SZ0
    cop2_put(17, 200);   // SZ1
    cop2_put(18, 300);   // SZ2
    cop2_put(19, 400);   // SZ3

    // For GPF/GPL: IR0 + IR1/2/3, MAC1/2/3 (read by GPL).
    cop2_put(8,  0x0800);   // IR0 = 0.5
    cop2_put(9,  0x0500);   // IR1
    cop2_put(10, 0x0600);   // IR2
    cop2_put(11, 0x0700);   // IR3
    cop2_put(25, 0x4000);   // MAC1
    cop2_put(26, 0x5000);   // MAC2
    cop2_put(27, 0x6000);   // MAC3
    cop2_put(24, 0);        // MAC0

    // FIFOs cleared (RGB unused, SXY unused).
    cop2_put(20, 0); cop2_put(21, 0); cop2_put(22, 0);
    cop2_put(12, 0); cop2_put(13, 0); cop2_put(14, 0);
    cop2_put(6, 0x00808080);  // RGBC

    cop2_putc(31, 0);
}

#define OP_AVSZ3        COP2_AVSZ3
#define OP_AVSZ4        COP2_AVSZ4
#define OP_GPF_SF1_LM1  COP2_GPF(1, 1)
#define OP_GPL_SF1_LM1  COP2_GPL(1, 1)

#define CANARY_SZ    0x0fffu
#define CANARY_ZSF   0x0123u
#define CANARY_IR0   0x0400u
#define CANARY_IR    0x0123u
#define CANARY_MAC   0x12345678u
