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
    .align 4
    .global storeahead
    .type storeahead, @function

/* Stores "li $v0, 1" over the nop at 2f with a constant address, then runs
   it, and puts the nop back. The patched word sits on a later i-cache line
   than the store, so it is fetched after the store has reached RAM. Returns
   1 when the patched instruction ran. */
storeahead:
    lui   $t0, %hi(2f)
    addiu $t0, $t0, %lo(2f)
    lui   $t1, 0x2402
    ori   $t1, $t1, 1
    move  $v0, $0
    sw    $t1, 0($t0)
    nop
    nop
    .align 4
2:
    nop
    sw    $0, 0($t0)
    jr    $ra
    nop

    .set pop
