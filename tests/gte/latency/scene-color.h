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

// Scene, opcodes and canaries for the color family, shared by
// tests/gte/latency-color/gte-latency-color.c and tests/gte/write-to-use/gwu-color.c.

#include "gte-latency-common.h"

// clang-format off

// CC and CDP read: LCM, BK, IR1/2/3, RGBC. CDP additionally reads FC, IR0.
static inline void scene_setup(void) {
    // LCM = identity diagonal
    cop2_putc(16, 0x00001000);
    cop2_putc(17, 0x00000000);
    cop2_putc(18, 0x00001000);
    cop2_putc(19, 0x00000000);
    cop2_putc(20, 0x1000);

    cop2_putc(13, 0); cop2_putc(14, 0); cop2_putc(15, 0);   // BK
    cop2_putc(21, 0x1000); cop2_putc(22, 0x1000); cop2_putc(23, 0x1000);  // FC

    cop2_put(6,  0x00808080);   // RGBC
    cop2_put(8,  0x0800);       // IR0
    cop2_put(9,  0x0500);       // IR1
    cop2_put(10, 0x0600);       // IR2
    cop2_put(11, 0x0700);       // IR3

    // FIFOs cleared.
    cop2_put(12, 0); cop2_put(13, 0); cop2_put(14, 0);
    cop2_put(16, 0); cop2_put(17, 0); cop2_put(18, 0); cop2_put(19, 0);
    cop2_put(20, 0); cop2_put(21, 0); cop2_put(22, 0);
    cop2_put(24, 0); cop2_put(25, 0); cop2_put(26, 0); cop2_put(27, 0);

    cop2_putc(31, 0);
}

#define OP_CC_SF1_LM1   COP2_CC(1, 1)
#define OP_CDP_SF1_LM1  COP2_CDP(1, 1)

#define CANARY_RGBC 0x00404040u
#define CANARY_IR0  0x0400u
#define CANARY_IR   0x0123u
#define CANARY_LMAT 0x07ff07ffu
#define CANARY_BK   0x00010000u
#define CANARY_FC   0x00010000u
