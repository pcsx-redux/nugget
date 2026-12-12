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
   that same slot on the way out. */

    .section .text, "ax", @progbits
    .set noreorder
    .align 2
    .global psxprintf
    .type psxprintf, @function
psxprintf:
    sw    $a1, 4($sp)
    sw    $a2, 8($sp)
    sw    $a3, 12($sp)
    addiu $sp, $sp, -0x28
    sw    $ra, 0x20($sp)
    jal   psxvprintf
    addiu $a1, $sp, 0x2c   /* ap = first variadic argument, caller's sp + 4 */
    lw    $ra, 0x20($sp)
    sw    $v0, 4($sp)      /* caller's sp - 0x24 */
    jr    $ra
    addiu $sp, $sp, 0x28
    .size psxprintf, .-psxprintf
