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

// Scene, opcodes and canaries for the lighting family, shared by
// tests/gte/latency/gte-latency.c and tests/gte/write-to-use/gwu-lighting.c.

#include "gte-latency-common.h"

// clang-format off

// Test scene used by all the lighting-family tests.
//
// LLM, LCM = identity diagonal (1.0 = 0x1000 in the 12.12 fixed-point
// the GTE uses).
//
// V0 = (0, 0, 0x1000)   normal facing the +Z light
// V1 = (0x1000, 0, 0)   normal along +X
// V2 = (0, 0x1000, 0)   normal along +Y
// BK = FC = 0
// RGBC = (R=0x80, G=0x80, B=0x80, CODE=0)
// IR0 = 0x1000          (used by INTPL/DCPL but kept stable across tests)
// IR1/2/3 baseline matches V0's lighting result
//
// We reset every input the lighting tests use, before every probe iteration,
// so prior canary writes can never leak between probes or tests.
static inline void scene_setup(void) {
    // LLM = identity diagonal
    cop2_putc(8,  0x00001000);
    cop2_putc(9,  0x00000000);
    cop2_putc(10, 0x00001000);
    cop2_putc(11, 0x00000000);
    cop2_putc(12, 0x1000);
    // LCM = identity diagonal
    cop2_putc(16, 0x00001000);
    cop2_putc(17, 0x00000000);
    cop2_putc(18, 0x00001000);
    cop2_putc(19, 0x00000000);
    cop2_putc(20, 0x1000);
    cop2_putc(13, 0); cop2_putc(14, 0); cop2_putc(15, 0);   // BK
    cop2_putc(21, 0); cop2_putc(22, 0); cop2_putc(23, 0);   // FC
    cop2_put(0, 0x00000000);                  // V0
    cop2_put(1, 0x00001000);
    cop2_put(2, (0x0000u << 16) | 0x1000u);   // V1
    cop2_put(3, 0);
    cop2_put(4, (0x1000u << 16) | 0x0000u);   // V2
    cop2_put(5, 0);
    cop2_put(6, 0x00808080);                  // RGBC
    cop2_put(8, 0x1000);                      // IR0 (12-bit unsigned, 1.0)
    cop2_putc(31, 0);                         // FLAG
}

// Compile-time GTE op encodings. The COP2_X(sf, lm) macros expand to
// integer constants, which is what the inline asm "i" constraint needs.
#define OP_NCCT_SF1_LM1   COP2_NCCT(1, 1)
#define OP_NCCS_SF1_LM1   COP2_NCCS(1, 1)
#define OP_NCDT_SF1_LM1   COP2_NCDT(1, 1)
#define OP_NCDS_SF1_LM1   COP2_NCDS(1, 1)
#define OP_NCT_SF1_LM1    COP2_NCT(1, 1)
#define OP_NCS_SF1_LM1    COP2_NCS(1, 1)

// Canary values: chosen to be wildly different from baseline and to
// produce clearly different outputs.
#define CANARY_VXY  0x40004000u   // VX=0x4000, VY=0x4000
// VZ canary chosen smaller than baseline (0x1000) so the perturbed
// pipeline doesn't saturate to the same RGB value as the baseline.
// 0x4000 was too large for NCT (no per-vertex color tint to shrink the
// pipeline output), causing the sanity-pre output to saturate to the
// same 0xff as baseline.
#define CANARY_VZ   0x00000100u
#define CANARY_RGBC 0x00404040u   // R=G=B=0x40 (half intensity)
#define CANARY_LMAT 0x00000800u   // 0.5 in matrix entry (vs identity 1.0=0x1000)
#define CANARY_BK   0x00010000u   // BK = 65536 (16.0)
#define CANARY_FC   0x00010000u   // FC = 65536

static inline void scene_setup_ncdt(void) {
    scene_setup();
    cop2_putc(21, 0x1000);   // RFC = 0x1000
    cop2_putc(22, 0x1000);   // GFC
    cop2_putc(23, 0x1000);   // BFC
    cop2_put(8,  0x0800);    // IR0 = 0.5 in 1.12
}
