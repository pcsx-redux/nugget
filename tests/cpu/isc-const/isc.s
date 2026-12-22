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

/* See isc-const.c. a0: the SR to run the access under, a1: the value to store, a2: a pointer to
   the same place, which only isc_lw uses. */

    .set noreorder

    .macro ENTER name
    .section .text.\name, "ax", @progbits
    .align 2
    .global \name
    .type \name, @function
\name:
    mfc0  $t0, $12
    nop
    mtc0  $a0, $12
    nop
    nop
    .endm

    .macro LEAVE
    nop
    nop
    mtc0  $t0, $12
    nop
    nop
    jr    $ra
    nop
    .endm

    ENTER isc_sw
    lui   $t1, %hi(isc_word)
    sw    $a1, %lo(isc_word)($t1)
    LEAVE

    ENTER isc_sh
    lui   $t1, %hi(isc_word)
    sh    $a1, %lo(isc_word)($t1)
    LEAVE

    ENTER isc_sb
    lui   $t1, %hi(isc_word)
    sb    $a1, %lo(isc_word)($t1)
    LEAVE

    ENTER isc_lw
    sw    $a1, 0($a2)
    lui   $t1, %hi(isc_word)
    lw    $v0, %lo(isc_word)($t1)
    LEAVE

    ENTER isc_sh_istat
    lui   $t1, 0x1f80
    sh    $a1, 0x1070($t1)
    LEAVE

    ENTER isc_sh_spu
    lui   $t1, 0x1f80
    sh    $a1, 0x1d84($t1)
    LEAVE

    .section .bss.isc_word, "aw", @nobits
    .align 2
    .global isc_word
isc_word:
    .space 4
