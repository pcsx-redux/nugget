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

/*
 * All of these take a0 = I/O base (1F800000h), a1 = value, a2 = output,
 * a3 = second value. The number in a name counts the nops after the reset.
 */

    .set noreorder
    .set noat

    .macro RESET_READ gap
    .global mdec_reset_read_\gap
    .type mdec_reset_read_\gap, @function
mdec_reset_read_\gap:
    sw    $a1, 0x1824($a0)
    .rept \gap
    nop
    .endr
    lw    $t0, 0x1824($a0)
    lw    $t1, 0x1824($a0)
    lw    $t2, 0x1824($a0)
    nop
    sw    $t0, 0($a2)
    sw    $t1, 4($a2)
    jr    $ra
    sw    $t2, 8($a2)
    .size mdec_reset_read_\gap, . - mdec_reset_read_\gap
    .endm

    .macro RESET_COMMAND gap
    .global mdec_reset_command_\gap
    .type mdec_reset_command_\gap, @function
mdec_reset_command_\gap:
    sw    $a1, 0x1824($a0)
    .rept \gap
    nop
    .endr
    sw    $a3, 0x1820($a0)
    jr    $ra
    nop
    .size mdec_reset_command_\gap, . - mdec_reset_command_\gap
    .endm

    .macro STORE name, op, offset
    .global \name
    .type \name, @function
\name:
    \op   $a1, (0x1820 + \offset)($a0)
    jr    $ra
    nop
    .size \name, . - \name
    .endm

    .section .text.mdec_status, "ax", @progbits
    .align 4

    RESET_READ 0
    RESET_READ 3
    RESET_READ 5
    RESET_READ 6
    RESET_READ 16
    RESET_COMMAND 0
    RESET_COMMAND 1
    RESET_COMMAND 2
    RESET_COMMAND 3
    RESET_COMMAND 6
    RESET_COMMAND 16

    .global mdec_reset_command_reads
    .type mdec_reset_command_reads, @function
mdec_reset_command_reads:
    sw    $a1, 0x1824($a0)
    lw    $zero, 0x1824($a0)
    lw    $zero, 0x1824($a0)
    sw    $a3, 0x1820($a0)
    jr    $ra
    nop
    .size mdec_reset_command_reads, . - mdec_reset_command_reads

/* A load from the address in a1, then one from the output port. */
    .global mdec_load_read
    .type mdec_load_read, @function
mdec_load_read:
    lw    $t0, 0($a1)
    lw    $t1, 0x1820($a0)
    nop
    sw    $t0, 0($a2)
    jr    $ra
    sw    $t1, 4($a2)
    .size mdec_load_read, . - mdec_load_read

    STORE mdec_sw0, sw, 0
    STORE mdec_sh0, sh, 0
    STORE mdec_sh2, sh, 2
    STORE mdec_sb0, sb, 0
    STORE mdec_sb1, sb, 1
    STORE mdec_sb2, sb, 2
    STORE mdec_sb3, sb, 3

/*
 * void mdec_run_cached(function, a1, a2, a3): calls it once on plain RAM, to
 * get it into the i-cache, then on the MDEC. It is here, next to the functions,
 * so that it cannot evict them. The load in between waits for the write buffer:
 * the stores of the first call would hold up the first store of the second.
 */
    .global mdec_run_cached
    .type mdec_run_cached, @function
mdec_run_cached:
    addiu $sp, $sp, -32
    sw    $ra, 28($sp)
    sw    $s0, 24($sp)
    move  $s0, $a0
    lui   $a0, %hi(s_ram)
    jalr  $s0
    addiu $a0, $a0, %lo(s_ram)
    lui   $a0, 0x1f80
    lw    $zero, 0x1070($a0)
    jalr  $s0
    nop
    lw    $ra, 28($sp)
    lw    $s0, 24($sp)
    jr    $ra
    addiu $sp, $sp, 32
    .size mdec_run_cached, . - mdec_run_cached

    .section .bss.mdec_status, "aw", @nobits
    .align 2
s_ram:
    .space 0x1828
