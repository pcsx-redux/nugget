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

    .set noreorder

/* int execChecked(void *header, int a, int b, uint32_t *out): calls Exec with
   known values in the registers it saves. out gets the stack pointer of the
   call, then sp, fp, gp and s0 after it. */
    .section .text.execChecked, "ax", @progbits
    .align 2
    .global execChecked
    .type execChecked, @function
execChecked:
    addiu $sp, $sp, -56
    sw    $ra, 52($sp)
    sw    $s0, 48($sp)
    sw    $fp, 44($sp)
    sw    $gp, 40($sp)
    sw    $s1, 36($sp)
    move  $s1, $a3
    li    $s0, 0x11110000
    li    $fp, 0x22220000
    li    $gp, 0x33330000
    sw    $sp, 0($s1)
    li    $t2, 0xa0
    jalr  $t2
    li    $t1, 0x43
    sw    $sp, 4($s1)
    sw    $fp, 8($s1)
    sw    $gp, 12($s1)
    sw    $s0, 16($s1)
    lw    $ra, 52($sp)
    lw    $s0, 48($sp)
    lw    $fp, 44($sp)
    lw    $gp, 40($sp)
    lw    $s1, 36($sp)
    jr    $ra
    addiu $sp, $sp, 56

/* The program Exec starts here: g_entered gets a0, a1, gp, sp and fp. */
    .section .text.execEntry, "ax", @progbits
    .align 2
    .global execEntry
    .type execEntry, @function
execEntry:
    lui   $t0, %hi(g_entered)
    addiu $t0, %lo(g_entered)
    sw    $a0, 0($t0)
    sw    $a1, 4($t0)
    sw    $gp, 8($t0)
    sw    $sp, 12($t0)
    sw    $fp, 16($t0)
    jr    $ra
    li    $v0, 9

/* int openChecked(const char *name, uint32_t *out): open() with known values in
   s0 to s7, whose values after the call go to out. */
    .section .text.openChecked, "ax", @progbits
    .align 2
    .global openChecked
    .type openChecked, @function
openChecked:
    addiu $sp, $sp, -64
    sw    $ra, 60($sp)
    sw    $s0, 56($sp)
    sw    $s1, 52($sp)
    sw    $s2, 48($sp)
    sw    $s3, 44($sp)
    sw    $s4, 40($sp)
    sw    $s5, 36($sp)
    sw    $s6, 32($sp)
    sw    $s7, 28($sp)
    sw    $a1, 24($sp)
    li    $s0, 1
    li    $s1, 2
    li    $s2, 3
    li    $s3, 4
    li    $s4, 5
    li    $s5, 6
    li    $s6, 7
    li    $s7, 8
    li    $a1, 1
    li    $t2, 0xb0
    jalr  $t2
    li    $t1, 0x32
    lw    $t0, 24($sp)
    lw    $ra, 60($sp)
    sw    $s0, 0($t0)
    sw    $s1, 4($t0)
    sw    $s2, 8($t0)
    sw    $s3, 12($t0)
    sw    $s4, 16($t0)
    sw    $s5, 20($t0)
    sw    $s6, 24($t0)
    sw    $s7, 28($t0)
    lw    $s0, 56($sp)
    lw    $s1, 52($sp)
    lw    $s2, 48($sp)
    lw    $s3, 44($sp)
    lw    $s4, 40($sp)
    lw    $s5, 36($sp)
    lw    $s6, 32($sp)
    lw    $s7, 28($sp)
    jr    $ra
    addiu $sp, $sp, 64
