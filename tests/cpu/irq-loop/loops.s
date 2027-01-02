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

    .set push
    .set noreorder
    .section .ramtext, "ax", @progbits
    .align 2

/* void loop...(volatile uint32_t * flag)

   Endless loops made of two pieces. The first piece clears the flag, the second
   one sets it. They end when the interrupt handler returns to loopExit. */

    .global loopBranchThenJump
    .type loopBranchThenJump, @function
loopBranchThenJump:
    li    $t0, 1
1:
    sw    $0, 0($a0)
    bnez  $t0, 2f
    nop
    nop
2:
    sw    $t0, 0($a0)
    nop
    nop
    j     1b
    nop

    .global loopTwoJumps
    .type loopTwoJumps, @function
loopTwoJumps:
    li    $t0, 1
1:
    sw    $0, 0($a0)
    j     2f
    nop
    nop
2:
    sw    $t0, 0($a0)
    nop
    nop
    j     1b
    nop

    .global loopExit
loopExit:
    jr    $ra
    nop

    .set pop
