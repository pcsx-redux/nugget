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

/* write, putchar and puts of the B0 table (and their A0 copies)
   leave the registers as the retail ones do after they have written to the
   console. Big Strike Bowling (USA) uses t5 without setting it after a
   write(1, ...), as an index: the retail kernel has left 0 there. */

    .set push
    .set noreorder
    .section .ramtext, "ax", @progbits
    .align 2

/* What the retail write leaves, for the text at $t2 and its size in $t3. */
    .macro console_registers
    li    $t0, 0xbfc06fdc  /* the retail console driver's function */
    li    $t4, 1
    move  $t5, $0
    move  $t6, $0
    move  $t7, $0
    li    $t8, 1
    move  $t9, $0
    .endm

/* int write(int fd, const void *buffer, int size) */
    .global user_write
    .type user_write, @function
user_write:
    addiu $sp, -32
    sw    $ra, 28($sp)
    sw    $a0, 32($sp)
    sw    $a1, 36($sp)
    sw    $t1, 24($sp)
    jal   psxwrite
    sw    $a2, 40($sp)
    lw    $a1, 32($sp)
    lw    $ra, 28($sp)
    sltiu $a1, $a1, 2      /* 0 and 1 are the console */
    beqz  $a1, 1f
    lw    $a1, 36($sp)
    bltz  $v0, 1f
    lw    $a2, 40($sp)
    move  $t2, $a1
    move  $t3, $a2
    lw    $t1, 24($sp)     /* the function's number */
    nop
    sll   $t1, 2           /* its offset in the table */
    li    $a1, 2
    console_registers
1:  jr    $ra
    addiu $sp, 32

/* void putchar(int c) */
    .global user_putchar
    .type user_putchar, @function
user_putchar:
    addiu $sp, -32
    sw    $ra, 28($sp)
    jal   psxputchar
    sw    $a0, 32($sp)
    lbu   $t6, 32($sp)
    jal   printableClass
    addiu $t2, $sp, 32
    lw    $ra, 28($sp)
    li    $a1, 2
    li    $a2, 1
    li    $t3, 1
    console_registers
    jr    $ra
    addiu $sp, 32

/* void puts(const char *text) */
    .global user_puts
    .type user_puts, @function
user_puts:
    addiu $sp, -32
    sw    $ra, 28($sp)
    jal   psxputs
    sw    $a0, 32($sp)
    lw    $v1, 32($sp)
    nop
    beqz  $v1, 2f
    li    $t6, '>'         /* "<NULL>" */
    lbu   $t6, 0($v1)
    nop
    beqz  $t6, 3f          /* an empty text writes nothing */
    nop
1:  lbu   $t3, 1($v1)      /* the last character */
    addiu $v1, 1
    beqz  $t3, 2f
    nop
    b     1b
    move  $t6, $t3
2:  jal   printableClass
    move  $t2, $sp
    move  $v1, $0
    li    $a1, 2
    li    $a2, 1
    li    $t3, 1
    console_registers
3:  lw    $ra, 28($sp)
    nop
    jr    $ra
    addiu $sp, 32

/* $t1 = the class bits the retail putchar has looked at for $t6: 1 upper case,
   2 lower case, 4 digit, 0x10 other printable. */
    .type printableClass, @function
printableClass:
    addiu $t1, $t6, -'0'
    sltiu $t1, $t1, 10
    bnez  $t1, 1f
    li    $t1, 4
    addiu $t1, $t6, -'A'
    sltiu $t1, $t1, 26
    bnez  $t1, 1f
    li    $t1, 1
    addiu $t1, $t6, -'a'
    sltiu $t1, $t1, 26
    bnez  $t1, 1f
    li    $t1, 2
    addiu $t1, $t6, -' '
    sltiu $t1, $t1, 95
    sll   $t1, $t1, 4
1:  jr    $ra
    nop

    .set pop
