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

// Scene, opcodes and canaries for the mvmva family, shared by
// tests/gte/latency-mvmva/gte-latency-mvmva.c and tests/gte/write-to-use/gwu-mvmva.c.

#include "gte-latency-common.h"

// clang-format off

// Common scene: all matrices identity-diagonal, all CVs non-zero, V0 and
// IR populated with non-axis-aligned values so every matrix entry counts.
static inline void scene_setup(void) {
    // Rotation matrix R = identity diagonal
    cop2_putc(0, 0x00001000); cop2_putc(1, 0x00000000);
    cop2_putc(2, 0x00001000); cop2_putc(3, 0x00000000);
    cop2_putc(4, 0x1000);

    // Translation
    cop2_putc(5, 100); cop2_putc(6, 200); cop2_putc(7, 0x4000);

    // Light matrix LL = identity diagonal
    cop2_putc(8,  0x00001000); cop2_putc(9,  0x00000000);
    cop2_putc(10, 0x00001000); cop2_putc(11, 0x00000000);
    cop2_putc(12, 0x1000);

    // BK
    cop2_putc(13, 0x800); cop2_putc(14, 0x800); cop2_putc(15, 0x800);

    // Color matrix LC = identity diagonal
    cop2_putc(16, 0x00001000); cop2_putc(17, 0x00000000);
    cop2_putc(18, 0x00001000); cop2_putc(19, 0x00000000);
    cop2_putc(20, 0x1000);

    // FC
    cop2_putc(21, 0x1000); cop2_putc(22, 0x1000); cop2_putc(23, 0x1000);

    // V0 (used by RT and LL variants)
    cop2_put(0, (0x0800u << 16) | 0x0600u); cop2_put(1, 0x00000A00);

    // IR (used by LC variant)
    cop2_put(8,  0x0800);   // IR0
    cop2_put(9,  0x0500);
    cop2_put(10, 0x0600);
    cop2_put(11, 0x0700);

    // Other state cleared.
    cop2_put(2, 0); cop2_put(3, 0); cop2_put(4, 0); cop2_put(5, 0);
    cop2_put(6, 0x00808080);
    cop2_put(12, 0); cop2_put(13, 0); cop2_put(14, 0);
    cop2_put(16, 0); cop2_put(17, 0); cop2_put(18, 0); cop2_put(19, 0);
    cop2_put(20, 0); cop2_put(21, 0); cop2_put(22, 0);
    cop2_put(24, 0); cop2_put(25, 0); cop2_put(26, 0); cop2_put(27, 0);

    cop2_putc(31, 0);
}

#define OP_MVMVA_RT_V0_TR  COP2_MVMVA(1, COP2_MX_RT, COP2_V_V0, COP2_CV_TR, 1)
#define OP_MVMVA_LL_V0_BK  COP2_MVMVA(1, COP2_MX_LL, COP2_V_V0, COP2_CV_BK, 1)
#define OP_MVMVA_LC_IR_BK  COP2_MVMVA(1, COP2_MX_LC, COP2_V_IR, COP2_CV_BK, 1)

#define CANARY_VXY  0x05000400u
#define CANARY_VZ   0x00000400u
#define CANARY_IR   0x0123u
#define CANARY_MAT  0x07ff07ffu
#define CANARY_TR   0x00007fffu
#define CANARY_BK   0x00010000u
