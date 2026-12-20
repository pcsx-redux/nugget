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

// GTE from a preprocessed assembly file: cop2.h for the constants and
// encoders, cop2.inc for the register moves.

#include "common/hardware/cop2.h"

    .include "common/hardware/cop2.inc"

    .set push
    .set noreorder

// The commands of gte_asm_ops in gte-asm.s, in the same order, through
// cop2.h.
    .section .rodata.gte_asm_pp_ops, "a", @progbits
    .align 2
    .global gte_asm_pp_ops
gte_asm_pp_ops:
    cop2 COP2_RTPS(0, 0)
    cop2 COP2_RTPS(1, 1)
    cop2 COP2_RTPT(1, 0)
    cop2 COP2_RTPT(0, 1)
    cop2 COP2_NCLIP
    cop2 COP2_OP_CP(1, 0)
    cop2 COP2_OP_CP(0, 1)
    cop2 COP2_DPCS(1, 0)
    cop2 COP2_DPCT(1, 0)
    cop2 COP2_DCPL(1, 0)
    cop2 COP2_INTPL(1, 0)
    cop2 COP2_MVMVA(1, COP2_MX_RT, COP2_V_V0, COP2_CV_TR, 0)
    cop2 COP2_MVMVA(1, COP2_MX_LL, COP2_V_IR, COP2_CV_BK, 1)
    cop2 COP2_MVMVA(0, COP2_MX_LC, COP2_V_V2, COP2_CV_NONE, 0)
    cop2 COP2_MVMVA(1, COP2_MX_BAD, COP2_V_V1, COP2_CV_FC, 1)
    cop2 COP2_NCS(1, 1)
    cop2 COP2_NCT(1, 1)
    cop2 COP2_NCCS(1, 1)
    cop2 COP2_NCCT(1, 1)
    cop2 COP2_NCDS(1, 1)
    cop2 COP2_NCDT(1, 1)
    cop2 COP2_CC(1, 1)
    cop2 COP2_CDP(1, 1)
    cop2 COP2_SQR(0, 0)
    cop2 COP2_SQR(1, 0)
    cop2 COP2_AVSZ3
    cop2 COP2_AVSZ4
    cop2 COP2_GPF(1, 0)
    cop2 COP2_GPL(1, 0)
    .global gte_asm_pp_ops_end
gte_asm_pp_ops_end:

// uint32_t gte_asm_pp_flag_bits(void): COP2_FLAG_ERROR | COP2_FLAG_IR0_SAT,
// as the assembler computes them.
    .section .text.gte_asm_pp_flag_bits, "ax", @progbits
    .align 2
    .global gte_asm_pp_flag_bits
    .type gte_asm_pp_flag_bits, @function
gte_asm_pp_flag_bits:
    lui   $v0, %hi(COP2_FLAG_ERROR | COP2_FLAG_IR0_SAT)
    jr    $ra
    ori   $v0, $v0, %lo(COP2_FLAG_ERROR | COP2_FLAG_IR0_SAT)
    .size gte_asm_pp_flag_bits, . - gte_asm_pp_flag_bits

// void gte_asm_pp_triangle(const int16_t verts[12], uint32_t out[5]):
// gte_asm_triangle again, with cop2.h's register indices and encoders.
    .section .text.gte_asm_pp_triangle, "ax", @progbits
    .align 2
    .global gte_asm_pp_triangle
    .type gte_asm_pp_triangle, @function
gte_asm_pp_triangle:
    lwgte COP2_VXY0, 0($a0)
    lwgte COP2_VZ0, 4($a0)
    lwgte COP2_VXY1, 8($a0)
    lwgte COP2_VZ1, 12($a0)
    lwgte COP2_VXY2, 16($a0)
    lwgte COP2_VZ2, 20($a0)
    nop
    nop
    cop2  COP2_RTPT(1, 0)
    swgte COP2_SXY0, 0($a1)
    swgte COP2_SXY1, 4($a1)
    swgte COP2_SXY2, 8($a1)
    cop2  COP2_NCLIP
    mfgte $t0, COP2_MAC0
    cop2  COP2_AVSZ3
    sw    $t0, 12($a1)
    mfgte $t0, COP2_OTZ
    nop
    jr    $ra
    sw    $t0, 16($a1)
    .size gte_asm_pp_triangle, . - gte_asm_pp_triangle

    .set pop
