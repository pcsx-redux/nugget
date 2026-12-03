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

/* One BCC/SR access from uncached code, with any exception it raises
   caught. a0 points at struct BusOp { biu, sr, addr, value, kind, v,
   cause, epc, badv, count } (kind 0 sw, 1 sh, 2 sb, 3 lw, 4 lh, 5 lb).
   Writes BCC, sets SR, runs the access, clears SR, puts BCC back to
   0001E988h, stores the loaded value and the last exception's Cause, EPC,
   BadVaddr and the exception count into the struct, restores SR.

   bus_handler is reached from the 80000080h vector while bus_op runs. It
   takes Cause, EPC and BadVaddr into v1, a2 and s0, counts in a3, and
   resumes at label 7, held in a1, so an access that faults falls through
   to the restore code. IRQs stay masked throughout. */

    .set noreorder
    .set noat
    .section .text.bus_op, "ax", @progbits
    .align 2
    .global bus_op
    .type bus_op, @function
bus_op:
    addiu $sp, $sp, -8
    sw    $s0, 0($sp)
    move  $t9, $ra
    bal   1f
    nop
1:
    lui   $t1, 0x1fff
    ori   $t1, $t1, 0xffff
    and   $t0, $ra, $t1
    lui   $t1, 0xa000
    or    $t0, $t0, $t1
    addiu $t0, $t0, 2f - 1b
    jr    $t0
    nop
2:
    mfc0  $t8, $12
    nop
    mtc0  $zero, $12
    nop
    nop
    addiu $a1, $t0, 7f - 2b
    lw    $t2, 0($a0)
    lw    $t3, 4($a0)
    lw    $t4, 8($a0)
    lw    $t5, 12($a0)
    lw    $t6, 16($a0)
    move  $v0, $zero
    move  $v1, $zero
    move  $a2, $zero
    move  $a3, $zero
    move  $s0, $zero
    lui   $t1, 0xfffe
    sw    $t2, 0x130($t1)
    nop
    nop
    nop
    nop
    mtc0  $t3, $12
    nop
    nop
    nop
    nop
    addiu $t7, $zero, 1
    beq   $t6, $t7, 11f
    nop
    addiu $t7, $zero, 2
    beq   $t6, $t7, 12f
    nop
    addiu $t7, $zero, 3
    beq   $t6, $t7, 13f
    nop
    addiu $t7, $zero, 4
    beq   $t6, $t7, 14f
    nop
    addiu $t7, $zero, 5
    beq   $t6, $t7, 15f
    nop
    sw    $t5, 0($t4)
    nop
    nop
    nop
    nop
    b     7f
    nop
11:
    sh    $t5, 0($t4)
    nop
    nop
    nop
    nop
    b     7f
    nop
12:
    sb    $t5, 0($t4)
    nop
    nop
    nop
    nop
    b     7f
    nop
13:
    lw    $v0, 0($t4)
    nop
    nop
    nop
    nop
    b     7f
    nop
14:
    lh    $v0, 0($t4)
    nop
    nop
    nop
    nop
    b     7f
    nop
15:
    lb    $v0, 0($t4)
    nop
    nop
    nop
    nop
7:
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    mtc0  $zero, $12
    nop
    nop
    nop
    nop
    lui   $t2, 0x0001
    ori   $t2, $t2, 0xe988
    lui   $t1, 0xfffe
    sw    $t2, 0x130($t1)
    nop
    nop
    nop
    nop
    sw    $v0, 20($a0)
    sw    $v1, 24($a0)
    sw    $a2, 28($a0)
    sw    $s0, 32($a0)
    sw    $a3, 36($a0)
    mtc0  $t8, $12
    nop
    nop
    lw    $s0, 0($sp)
    addiu $sp, $sp, 8
    jr    $t9
    nop

    .section .text.bus_handler, "ax", @progbits
    .align 2
    .global bus_handler
    .type bus_handler, @function
bus_handler:
    mfc0  $v1, $13
    mfc0  $a2, $14
    mfc0  $s0, $8
    addiu $a3, $a3, 1
    jr    $a1
    rfe
