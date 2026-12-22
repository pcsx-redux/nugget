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

/* void trap_call(struct Trap *t)
   Runs t->entry with a0-a3 and t0 loaded from t and SR = t->sr, until it
   returns or raises its first exception, then restores SR and returns. The
   GPRs at that point, and Cause, EPC, BadVaddr, SR, TAR and DCIC if there was
   an exception, are left in t. entry may destroy any register but gp.

   trap_vector40 and trap_vector80 are copied over the two exception vectors
   by the caller. The 80h one copies t0 before doing anything else, so an
   exception right behind a load of t0 shows what the handler finds there.
   The 40h one turns the debug unit off before its first jump.

   With t->resume set, an interrupt is acknowledged and returned from
   instead, and entry carries on; t->count still counts it. */

    .set T_ENTRY, 0
    .set T_SR, 4
    .set T_IN, 8
    .set T_T0, 24
    .set T_RESUME, 28
    .set T_SP, 32
    .set T_COUNT, 36
    .set T_VECTOR, 40
    .set T_CAUSE, 44
    .set T_EPC, 48
    .set T_BADV, 52
    .set T_SRAT, 56
    .set T_TAR, 60
    .set T_DCIC, 64
    .set T_FIRST, 68
    .set T_REGS, 72

    .set push
    .set noreorder
    .set noat
    .section .text.trap, "ax", @progbits
    .balign 16
    .global trap_begin
trap_begin:

    .macro SAVE_REGS
    .irp r, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 28, 29, 30, 31
    sw    $\r, (T_REGS + 4 * \r)($k0)
    .endr
    .endm

    .global trap_call
    .type trap_call, @function
trap_call:
    addiu $sp, $sp, -56
    sw    $s0, 0($sp)
    sw    $s1, 4($sp)
    sw    $s2, 8($sp)
    sw    $s3, 12($sp)
    sw    $s4, 16($sp)
    sw    $s5, 20($sp)
    sw    $s6, 24($sp)
    sw    $s7, 28($sp)
    sw    $s8, 32($sp)
    sw    $ra, 36($sp)
    mfc0  $t1, $12
    lui   $at, %hi(trap_current)
    sw    $t1, 40($sp)
    sw    $a0, %lo(trap_current)($at)
    sw    $sp, T_SP($a0)
    sw    $0, T_COUNT($a0)
    lw    $t1, T_SR($a0)
    lw    $t8, T_ENTRY($a0)
    lw    $t0, T_T0($a0)
    lw    $a1, (T_IN + 4)($a0)
    lw    $a2, (T_IN + 8)($a0)
    lw    $a3, (T_IN + 12)($a0)
    lw    $a0, T_IN($a0)
    mtc0  $t1, $12
    nop
    nop
    nop
    nop
    jalr  $t8
    nop
    lui   $k0, %hi(trap_current)
    lw    $k0, %lo(trap_current)($k0)
    nop
    SAVE_REGS
trap_leave:
    lw    $sp, T_SP($k0)
    mtc0  $0, $7
    nop
    lw    $t1, 40($sp)
    nop
    mtc0  $t1, $12
    nop
    nop
    lw    $s0, 0($sp)
    lw    $s1, 4($sp)
    lw    $s2, 8($sp)
    lw    $s3, 12($sp)
    lw    $s4, 16($sp)
    lw    $s5, 20($sp)
    lw    $s6, 24($sp)
    lw    $s7, 28($sp)
    lw    $s8, 32($sp)
    lw    $ra, 36($sp)
    nop
    jr    $ra
    addiu $sp, $sp, 56

trap_handler80:
    lui   $k0, %hi(trap_current)
    lw    $k0, %lo(trap_current)($k0)
    nop
    sw    $k1, T_FIRST($k0)
    mfc0  $k1, $7
    nop
    sw    $k1, T_DCIC($k0)
    addiu $k1, $0, 0x80
trap_common:
    sw    $k1, T_VECTOR($k0)
    lw    $k1, T_COUNT($k0)
    nop
    addiu $k1, $k1, 1
    sw    $k1, T_COUNT($k0)
    mfc0  $k1, $14
    nop
    sw    $k1, T_EPC($k0)
    mfc0  $k1, $8
    nop
    sw    $k1, T_BADV($k0)
    mfc0  $k1, $12
    nop
    sw    $k1, T_SRAT($k0)
    mfc0  $k1, $6
    nop
    sw    $k1, T_TAR($k0)
    mfc0  $k1, $13
    nop
    sw    $k1, T_CAUSE($k0)
    mtc0  $0, $13
    andi  $k1, $k1, 0x7c
    bnez  $k1, 1f
    lw    $k1, T_RESUME($k0)
    nop
    beqz  $k1, 1f
    lw    $k1, T_EPC($k0)
    nop
    jr    $k1
    rfe
1:
    SAVE_REGS
    b     trap_leave
    nop

trap_handler40:
    lui   $k0, %hi(trap_current)
    lw    $k0, %lo(trap_current)($k0)
    nop
    sw    $k1, T_DCIC($k0)
    b     trap_common
    addiu $k1, $0, 0x40

    .global trap_vector40
trap_vector40:
    mfc0  $k1, $7
    nop
    mtc0  $0, $7
    nop
    nop
    nop
    j     trap_handler40
    nop

    .global trap_vector80
trap_vector80:
    move  $k1, $t0
    j     trap_handler80
    nop
    nop

    .global trap_end
trap_end:

    .section .bss.trap, "aw", @nobits
    .balign 4
trap_current:
    .space 4
    .set pop
