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

/* The retail printf, A(0x3f), is a 0x18 byte wrapper around a core with a
   0x230 byte frame, which keeps its character count at the caller's sp - 0x24.
   Some software reads that word back from the dead stack after a printf, such
   as Haujobb's Orgonakkumulator after a printf(""), so leave the count in
   that same slot on the way out.

   The rest of those frames, a number buffer for most of it, is not written by
   a printf of plain text. The Italian Job (USA) has its live stack there when
   it calls printf from a second, higher stack, so the code behind this wrapper
   starts 0x140 bytes lower and $ra is kept where the retail one is. It must not
   go below the retail printf either, 0x2b0 bytes: the same game also calls it
   with its stack in the 1 KB scratchpad. */

    .section .text, "ax", @progbits
    .set noreorder
    .align 2
    .global psxprintf
    .type psxprintf, @function
psxprintf:
    sw    $a1, 4($sp)
    sw    $a2, 8($sp)
    sw    $a3, 12($sp)
    addiu $sp, $sp, -0x140
    sw    $ra, 0x13c($sp)
    sw    $a0, 0x20($sp)
    jal   psxvprintf
    addiu $a1, $sp, 0x144  /* ap = first variadic argument, caller's sp + 4 */
    /* The registers as the retail one leaves them. */
    lw    $a0, 0x20($sp)
    lw    $ra, 0x13c($sp)
    b     deadStack
    move  $a1, $a0
2:  lbu   $a0, 0($a0)
    li    $a3, '*'
    li    $t0, 'D'
    li    $t1, '2'
    li    $t2, '-'
    li    $t3, ' '
    li    $t4, '#'
    beqz  $a0, 1f          /* an empty text writes nothing */
    li    $t5, '+'
    move  $v1, $0
    move  $a0, $0
    li    $a1, 2
    li    $a2, 1
    move  $t6, $0
    move  $t7, $0
    li    $t8, 1
    move  $t9, $0
1:
    sw    $v0, 0x11c($sp)  /* caller's sp - 0x24 */
    jr    $ra
    addiu $sp, $sp, 0x140

/* What the retail printf leaves at the deep end of its stack, for the format at
   $a1: the frames that wrote its last character (caller's sp - 0x298) and its
   last line feed or tab (sp - 0x2b0). The first word of each is the retail
   printf's s0: the caller's until the first conversion, 0 for the characters of
   a conversion, -1 for the text after one. Formula 1 (USA) (Rev 1) sends the
   whole RAM to the MDEC when its first movie is late, and that word, just after
   printf("Random : %d\n"), makes the MDEC skip the kernel. */
deadStack:
    move  $t0, $s0
    li    $t1, 0x2cdc
    li    $t2, 0x4124
    li    $t3, 0x8674
    li    $t4, 1
3:  lbu   $a2, 0($a1)
    li    $t5, '%'
    beqz  $a2, 2b
    li    $t6, '\n'
    beq   $a2, $t5, 6f
    li    $t5, '\t'
    beq   $a2, $t6, 4f
    nop
    bne   $a2, $t5, 5f
    nop
4:  sw    $t0, -0x170($sp)
    sw    $0, -0x16c($sp)
    sw    $a1, -0x168($sp)
    sw    $t1, -0x164($sp)
    sw    $t2, -0x144($sp)
    sw    $t3, -0x13c($sp)
    addiu $t7, $sp, -0x120
    sw    $t7, -0x134($sp)
    sw    $t4, -0x130($sp)
    bne   $a2, $t5, 5f
    nop
    b     3b               /* a tab */
    addiu $a1, $a1, 1
5:  sw    $t0, -0x158($sp)
    sw    $0, -0x154($sp)
    sw    $a1, -0x150($sp)
    sw    $t1, -0x14c($sp)
    b     3b
    addiu $a1, $a1, 1

6:  addiu $a1, $a1, 1      /* a conversion: up to its letter or second % */
    lbu   $a2, 0($a1)
    nop
    beqz  $a2, 2b
    sltiu $t5, $a2, '@'    /* flags, digits, '.' and '*' are below the letters */
    li    $t6, '%'
    beq   $a2, $t6, 7f
    li    $t6, 'l'
    bnez  $t5, 6b
    nop
    beq   $a2, $t6, 6b
    li    $t6, 'h'
    beq   $a2, $t6, 6b
    nop
7:  sw    $0, -0x158($sp)
    sw    $0, -0x154($sp)
    sw    $a1, -0x150($sp)
    sw    $t1, -0x14c($sp)
    li    $t0, -1
    b     3b
    addiu $a1, $a1, 1
    .size psxprintf, .-psxprintf
