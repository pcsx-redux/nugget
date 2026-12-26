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
    .section .text.printfOnStack, "ax", @progbits
    .align 2
    .global printfOnStack
/* void printfOnStack(uint32_t *stack, const char *format, int value, uint32_t s0, uint32_t registers[2])
   Calls printf with the stack pointer at `stack` and this s0, and puts what it
   leaves in t1 and t5 in registers. */
printfOnStack:
    addiu $sp, $sp, -32
    sw    $ra, 28($sp)
    sw    $s0, 24($sp)
    sw    $s1, 20($sp)
    move  $s1, $sp
    move  $sp, $a0
    move  $s0, $a3
    move  $a0, $a1
    move  $a1, $a2
    li    $t5, 0xb00b
    li    $t2, 0xa0
    jalr  $t2
    li    $t1, 0x3f
    move  $sp, $s1
    lw    $t2, 48($sp)
    lw    $ra, 28($sp)
    sw    $t1, 0($t2)
    sw    $t5, 4($t2)
    lw    $s0, 24($sp)
    lw    $s1, 20($sp)
    jr    $ra
    addiu $sp, $sp, 32
