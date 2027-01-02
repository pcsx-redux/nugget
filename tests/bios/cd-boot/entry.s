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
    .section .text._start, "ax", @progbits
    .align 2
    .global _start
    .type _start, @function
/* Hands the values the program was entered with to main. The program never
   returns, and nothing it does needs its .bss cleared. */
_start:
    move  $a2, $sp
    or    $a3, $s1, $s2
    or    $a3, $a3, $s3
    or    $a3, $a3, $s4
    or    $a3, $a3, $s5
    or    $a3, $a3, $s6
    or    $a3, $a3, $s7
    lui   $t0, %hi(g_header)
    sw    $s0, %lo(g_header)($t0)
    j     main
    nop
