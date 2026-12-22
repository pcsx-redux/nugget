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
    .section .text.bioscall, "ax", @progbits
    .align 2
    .global bioscall
/* uint32_t bioscall(uint32_t table, uint32_t index, a, b, c, d, e) */
bioscall:
    addiu $sp, $sp, -32
    sw    $ra, 28($sp)
    move  $t2, $a0
    move  $t1, $a1
    move  $a0, $a2
    move  $a1, $a3
    lw    $a2, 48($sp)
    lw    $a3, 52($sp)
    lw    $t0, 56($sp)
    jalr  $t2
    sw    $t0, 16($sp)
    lw    $ra, 28($sp)
    addiu $sp, $sp, 32
    jr    $ra
    nop

    .section .text.rawSyscall, "ax", @progbits
    .align 2
    .global rawSyscall
/* uint32_t rawSyscall(uint32_t number, uint32_t v0): SYSCALL with $v0 loaded, returns $v0 */
rawSyscall:
    move  $v0, $a1
    syscall
    jr    $ra
    nop
