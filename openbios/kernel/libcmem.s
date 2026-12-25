/*

MIT License

Copyright (c) 2019 PCSX-Redux authors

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

/* The memory functions of the A0 table leave the registers as the retail ones
   do: v1 is the first pointer, a0 and a1 are past the last byte
   done, a2 is what is left to do. Private Collection - Tokimeki Memorial
   (Japan) calls a function without its argument, which then is the a0 that
   memcpy has left: it has to be a multiple of 4 there. */

    .set push
    .set noreorder
    .section .text, "ax", @progbits
    .align 2

/* void *psxmemcpy(void *dst, const void *src, int n)
   Returns dst, also when there is nothing to do. */
    .global psxmemcpy
    .type psxmemcpy, @function
psxmemcpy:
    beqz  $a0, returnNull
    nop
    move  $v1, $a0
copyForwards:
    blez  $a2, 2f
    nop
1:  lbu   $t6, 0($a1)
    addiu $a2, -1
    addiu $a1, 1
    sb    $t6, 0($a0)
    bgtz  $a2, 1b
    addiu $a0, 1
2:  jr    $ra
    move  $v0, $v1

returnNull:
    jr    $ra
    move  $v0, $0

/* const void *psxbcopy(const void *src, void *dst, int n)
   Returns src, also when there is nothing to do. */
    .global psxbcopy
    .type psxbcopy, @function
psxbcopy:
    beqz  $a0, returnNull
    nop
    move  $v1, $a0
    blez  $a2, 2f
    nop
1:  lbu   $t6, 0($a0)
    addiu $a2, -1
    addiu $a0, 1
    sb    $t6, 0($a1)
    bgtz  $a2, 1b
    addiu $a1, 1
2:  jr    $ra
    move  $v0, $v1

/* void *psxmemmove(void *dst, const void *src, int n)
   When the destination starts inside the source, the retail one copies
   backwards, and copies one byte more than asked. Forwards it is memcpy. */
    .global psxmemmove
    .type psxmemmove, @function
psxmemmove:
    beqz  $a0, returnNull
    sltu  $t6, $a1, $a0
    beqz  $t6, copyForwards
    move  $v1, $a0
    addu  $t6, $a1, $a2
    sltu  $t6, $a0, $t6
    beqz  $t6, copyForwards
    nop
    blez  $a2, 2f
    nop
    addu  $a0, $a0, $a2
    addu  $a1, $a1, $a2
1:  lbu   $t6, 0($a1)
    addiu $a2, -1
    addiu $a1, -1
    sb    $t6, 0($a0)
    bgez  $a2, 1b
    addiu $a0, -1
2:  jr    $ra
    move  $v0, $v1

/* void *psxmemset(void *ptr, int c, int n)
   Returns null when there is nothing to do. */
    .global psxmemset
    .type psxmemset, @function
psxmemset:
    beqz  $a0, returnNull
    andi  $a1, 0xff
    blez  $a2, returnNull
    nop
    move  $v1, $a0
1:  addiu $a2, -1
    sb    $a1, 0($a0)
    bgtz  $a2, 1b
    addiu $a0, 1
    jr    $ra
    move  $v0, $v1

/* void *psxbzeroA0(void *ptr, int n)
   Returns null when there is nothing to do. The kernel has its own psxbzero. */
    .global psxbzeroA0
    .type psxbzeroA0, @function
psxbzeroA0:
    beqz  $a0, returnNull
    nop
    blez  $a1, returnNull
    nop
    move  $v1, $a0
1:  addiu $a1, -1
    sb    $0, 0($a0)
    bgtz  $a1, 1b
    addiu $a0, 1
    jr    $ra
    move  $v0, $v1

    .set pop
