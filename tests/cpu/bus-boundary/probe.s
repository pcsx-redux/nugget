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


/* One word access from uncached code with any exception it raises caught.
   a0 points at struct BusOp:
     0 addr, 4 value, 8 kind (0 sw, 1 lw), 12 ramsize (FFFFFFFFh = leave
     1F801060h alone, else the value to write there for the access),
     16 v, 20 cause, 24 epc, 28 badv, 32 count, 36 pc (KSEG1 address of
     the access instruction), 40 ramsize read back during the access,
     44 ramsize read before (what gets restored).

   Runs at its KSEG1 alias with SR = 0 (IRQs masked, IsC clear). Before
   and after the access it invalidates i-cache line 8 (tag test mode,
   BCC 0001E90Ch, IsC, store 0 to 80000080h), so the 80000080h vector is
   fetched from RAM, where the caller has put a stub that jumps to
   bus_handler. The caller restores the vector afterwards.

   RAM_SIZE is written, read back, the access made, and the old value
   written back, all from this code, which lives below 1MB; nothing
   between the write and the restore touches RAM above 1MB (no stack).

   bus_handler takes Cause, EPC and BadVaddr into v1, a2 and s0, counts in
   a3 and resumes at label 7, held in a1. */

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
    /* invalidate i-cache line 8 */
    lui   $t1, 0xfffe
    lw    $s0, 0x130($t1)
    lui   $t2, 0x0001
    ori   $t2, $t2, 0xe90c
    sw    $t2, 0x130($t1)
    nop
    nop
    nop
    nop
    lui   $t2, 0x0001
    mtc0  $t2, $12
    nop
    nop
    nop
    nop
    lui   $t2, 0x8000
    sw    $zero, 0x80($t2)
    nop
    nop
    nop
    nop
    mtc0  $zero, $12
    nop
    nop
    nop
    nop
    sw    $s0, 0x130($t1)
    nop
    nop
    nop
    nop
    move  $at, $s0               /* keep BCC for the second invalidate */

    addiu $a1, $t0, 7f - 2b
    lw    $t4, 0($a0)            /* addr */
    lw    $t5, 4($a0)            /* value */
    lw    $t6, 8($a0)            /* kind */
    lw    $t7, 12($a0)           /* ramsize */
    move  $v0, $zero
    move  $v1, $zero
    move  $a2, $zero
    move  $a3, $zero
    move  $s0, $zero
    lui   $t1, 0xbf80
    lw    $t3, 0x1060($t1)       /* RAM_SIZE before */
    nop
    move  $t2, $t3               /* RAM_SIZE during, if unchanged */
    addiu $t1, $zero, -1
    beq   $t7, $t1, 3f
    nop
    lui   $t1, 0xbf80
    sw    $t7, 0x1060($t1)
    lw    $t2, 0x1060($t1)       /* read back, also waits for the write */
    nop
    nop
    nop
    nop
3:
    bne   $t6, $zero, 13f
    nop
    addiu $t1, $t0, 10f - 2b
    sw    $t1, 36($a0)
10:
    sw    $t5, 0($t4)
    nop
    nop
    nop
    nop
    b     7f
    nop
13:
    addiu $t1, $t0, 14f - 2b
    sw    $t1, 36($a0)
    sw    $t5, 4($a0)            /* unchanged; leaves value on the bus */
14:
    lw    $v0, 0($t4)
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
    mtc0  $zero, $12
    nop
    nop
    nop
    nop
    addiu $t1, $zero, -1
    beq   $t7, $t1, 8f
    nop
    lui   $t1, 0xbf80
    sw    $t3, 0x1060($t1)       /* restore RAM_SIZE */
    lw    $t1, 0x1060($t1)
    nop
    nop
    nop
    nop
8:
    sw    $v0, 16($a0)
    sw    $v1, 20($a0)
    sw    $a2, 24($a0)
    sw    $s0, 28($a0)
    sw    $a3, 32($a0)
    sw    $t2, 40($a0)
    sw    $t3, 44($a0)
    /* invalidate i-cache line 8 again: it may now hold the stub */
    lui   $t1, 0xfffe
    lui   $t2, 0x0001
    ori   $t2, $t2, 0xe90c
    sw    $t2, 0x130($t1)
    nop
    nop
    nop
    nop
    lui   $t2, 0x0001
    mtc0  $t2, $12
    nop
    nop
    nop
    nop
    lui   $t2, 0x8000
    sw    $zero, 0x80($t2)
    nop
    nop
    nop
    nop
    mtc0  $zero, $12
    nop
    nop
    nop
    nop
    sw    $at, 0x130($t1)
    nop
    nop
    nop
    nop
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
