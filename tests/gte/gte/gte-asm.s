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

# GTE from plain assembly through cop2.inc: register names and commands.

    .include "common/hardware/cop2.inc"

    .set push
    .set noreorder

# Every command macro, as data, in the order gte-asm.c checks against
# cop2.h's encoders.
    .section .rodata.gte_asm_ops, "a", @progbits
    .align 2
    .global gte_asm_ops
gte_asm_ops:
    rtps  0, 0
    rtps  1, 1
    rtpt  1, 0
    rtpt  0, 1
    nclip
    op    1, 0
    op    0, 1
    dpcs  1, 0
    dpct  1, 0
    dcpl  1, 0
    intpl 1, 0
    mvmva 1, 0, 0, 0, 0
    mvmva 1, 1, 3, 1, 1
    mvmva 0, 2, 2, 3, 0
    mvmva 1, 3, 1, 2, 1
    ncs   1, 1
    nct   1, 1
    nccs  1, 1
    ncct  1, 1
    ncds  1, 1
    ncdt  1, 1
    cc    1, 1
    cdp   1, 1
    sqr   0, 0
    sqr   1, 0
    avsz3
    avsz4
    gpf   1, 0
    gpl   1, 0
    .global gte_asm_ops_end
gte_asm_ops_end:

# The register moves by name, each beside the same instruction written with
# numbers.
    .global gte_asm_moves
gte_asm_moves:
    mtgte $t0, COP2_SXY0
    mtc2  $t0, $12
    mfgte $v0, COP2_MAC0
    mfc2  $v0, $24
    ctgte $a1, COP2_FLAG
    ctc2  $a1, $31
    cfgte $a2, COP2_ZSF3
    cfc2  $a2, $29
    lwgte COP2_VZ2, 20($a0)
    lwc2  $5, 20($a0)
    swgte COP2_OTZ, -8($sp)
    swc2  $7, -8($sp)
    .global gte_asm_moves_end
gte_asm_moves_end:

# void gte_asm_triangle(const int16_t verts[12], uint32_t out[5]):
# RTPT on three (x, y, z, pad) vertices, then NCLIP and AVSZ3. out gets
# SXY0, SXY1, SXY2, MAC0 and OTZ.
    .section .text.gte_asm_triangle, "ax", @progbits
    .align 2
    .global gte_asm_triangle
    .type gte_asm_triangle, @function
gte_asm_triangle:
    lwgte COP2_VXY0, 0($a0)
    lwgte COP2_VZ0, 4($a0)
    lwgte COP2_VXY1, 8($a0)
    lwgte COP2_VZ1, 12($a0)
    lwgte COP2_VXY2, 16($a0)
    lwgte COP2_VZ2, 20($a0)
    nop
    nop
    rtpt  1, 0
    swgte COP2_SXY0, 0($a1)
    swgte COP2_SXY1, 4($a1)
    swgte COP2_SXY2, 8($a1)
    nclip
    mfgte $t0, COP2_MAC0
    avsz3
    sw    $t0, 12($a1)
    mfgte $t0, COP2_OTZ
    nop
    jr    $ra
    sw    $t0, 16($a1)
    .size gte_asm_triangle, . - gte_asm_triangle

    .set pop
