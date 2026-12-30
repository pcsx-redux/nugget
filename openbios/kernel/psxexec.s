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

    .section .text, "ax", @progbits
    .set noreorder
    .align 2
    .global exec
    .cfi_sections .debug_frame, .eh_frame
    .cfi_startproc
    .ent    exec
    .type   exec, @function
    /* is there a way to access a C-struct in assembly? */
exec:
    sw    $s0, 0x38($a0) /* header->savedS0 */
    sw    $ra, 0x34($a0) /* header->savedRA */
    sw    $sp, 0x28($a0) /* header->savedSP */
    sw    $s8, 0x2c($a0) /* header->savedS8 */
    sw    $gp, 0x30($a0) /* header->savedGP */
    .cfi_def_cfa $a0, 0  /* the header, where the caller's registers are now */
    .cfi_offset $ra, 0x34
    .cfi_offset $sp, 0x28
    .cfi_offset $s8, 0x2c
    .cfi_offset $gp, 0x30
    .cfi_offset $s0, 0x38

    lw    $t0, 0x1c($a0) /* t0 = header->bss_size */
    lw    $t3, 0x20($a0) /* t3 = stack_start */

    beqz  $t0, skipBSS   /* t0 = bss_size */
    move  $s0, $a0       /* s0 = header */
    .cfi_def_cfa_register $s0

    lw    $t1, 0x18($a0) /* t1 = bss_start */

clearBSS:
    addi  $t0, -4
    sw    $0, 0($t1)
    bgtz  $t0, clearBSS
    addi  $t1, 4

skipBSS:
    beqz  $t3, noStack
    lw    $t2, 0x00($a0) /* t2 = pc */

    lw    $t1, 0x24($a0) /* t1 = stack_size */
    nop
    add   $sp, $t3, $t1
    move  $s8, $sp

noStack:
    lw    $gp, 0x04($a0)
    move  $a0, $a1       /* shifting argc */
    jalr  $t2
    move  $a1, $a2       /* shifting argv */

    lw    $ra, 0x34($s0) /* header->savedRA */
    lw    $sp, 0x28($s0) /* header->savedSP */
    lw    $s8, 0x2c($s0) /* header->savedS8 */
    lw    $gp, 0x30($s0) /* header->savedGP */
    lw    $s0, 0x38($s0) /* header->savedS0 */
    .cfi_def_cfa $sp, 0  /* the stack frame pointer is sp again */
    .cfi_restore $ra
    .cfi_restore $sp
    .cfi_restore $s8
    .cfi_restore $gp
    .cfi_restore $s0
    jr    $ra
    li    $v0, 1

    .cfi_endproc
    .end exec
    .size exec, .-exec

/* int bootExec(struct psxExeHeader *header, int argc, char **argv)
   exec for the program the kernel boots. The retail kernels enter it with
   nulls in s1 to s7, where a call of exec from a program passes on what the
   caller has. Ayrton Senna Kart Duel 2 (Europe) uses them before it sets them. */
    .align 2
    .global bootExec
    .cfi_startproc
    .ent    bootExec
    .type   bootExec, @function
bootExec:
    addiu $sp, -48
    .cfi_def_cfa_offset 48
    sw    $ra, 44($sp)
    .cfi_offset $ra, -4
    sw    $s1, 16($sp)
    sw    $s2, 20($sp)
    sw    $s3, 24($sp)
    sw    $s4, 28($sp)
    sw    $s5, 32($sp)
    sw    $s6, 36($sp)
    sw    $s7, 40($sp)
    move  $s1, $0
    move  $s2, $0
    move  $s3, $0
    move  $s4, $0
    move  $s5, $0
    move  $s6, $0
    jal   exec
    move  $s7, $0
    lw    $ra, 44($sp)
    lw    $s1, 16($sp)
    lw    $s2, 20($sp)
    lw    $s3, 24($sp)
    lw    $s4, 28($sp)
    lw    $s5, 32($sp)
    lw    $s6, 36($sp)
    lw    $s7, 40($sp)
    jr    $ra
    addiu $sp, 48
    .cfi_endproc
    .end bootExec
    .size bootExec, .-bootExec
