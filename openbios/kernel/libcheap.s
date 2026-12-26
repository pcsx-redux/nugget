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

/* malloc, free and InitHeap of the A0 table leave the registers
   as the retail ones do. International Moto X (Europe) calls a function
   without setting the v1 it uses, which then is the 1 that malloc has left. */

    .set push
    .set noreorder
    .section .ramtext, "ax", @progbits
    .align 2

/* void *user_malloc(size_t size)
   userMalloc fills in v1, a0 and, when it adds a block, a1 and a2. */
    .global user_malloc
    .type user_malloc, @function
user_malloc:
    addiu $sp, -40
    sw    $ra, 36($sp)
    sw    $a1, 24($sp)
    sw    $a2, 28($sp)
    sw    $a3, 32($sp)
    jal   userMalloc
    addiu $a1, $sp, 16
    lw    $ra, 36($sp)
    lw    $v1, 16($sp)
    lw    $a0, 20($sp)
    lw    $a1, 24($sp)
    lw    $a2, 28($sp)
    lw    $a3, 32($sp)
    jr    $ra
    addiu $sp, 40

/* void user_free(void *ptr): sets bit 0 of the header, and changes no register
   a program may look at, v0 included. */
    .global user_free
    .type user_free, @function
user_free:
    beqz  $a0, 1f
    nop
    lw    $t6, -4($a0)
    nop
    ori   $t6, 1
    sw    $t6, -4($a0)
1:  jr    $ra
    nop

/* void user_initheap(void *base, size_t size): changes none of them, v0 included. */
    .global user_initheap
    .type user_initheap, @function
user_initheap:
    addiu $sp, -48
    sw    $ra, 40($sp)
    sw    $v0, 36($sp)
    sw    $v1, 16($sp)
    sw    $a0, 20($sp)
    sw    $a1, 24($sp)
    sw    $a2, 28($sp)
    jal   userInitHeap
    sw    $a3, 32($sp)
    lw    $ra, 40($sp)
    lw    $v1, 16($sp)
    lw    $a0, 20($sp)
    lw    $a1, 24($sp)
    lw    $a2, 28($sp)
    lw    $a3, 32($sp)
    lw    $v0, 36($sp)
    jr    $ra
    addiu $sp, 48

    .set pop
