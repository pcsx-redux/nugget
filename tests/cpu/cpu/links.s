/*

MIT License

Copyright (c) 2021 PCSX-Redux authors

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
    .global lwandlink
    .type lwandlink, @function

lwandlink:
    move  $t0, $ra
    sw    $0, -32($sp)
    lw    $ra, -32($sp)
    jal   1f
    nop

    .global lwandlink_link
lwandlink_link:
1:
    jr    $t0
    move  $v0, $ra

    .global linkandload
    .type linkandload, @function

linkandload:
    move  $t0, $ra
    jal   1f
    move  $ra, $0
1:
    jr    $t0
    move  $v0, $ra

    .global nolink
    .type nolink, @function

nolink:
    move  $t0, $ra
    move  $ra, $0

    bltzal $0, 1f
    nop

    .global nolink_link
nolink_link:
    jr    $t0
    move  $v0, $ra

1:
    jr    $t0
    move  $v0, $0

    /* gas refuses $ra as the tested register of these two: op is the opcode
       word with an offset of 3, to label 2 */
    .macro LINK_TEST name, op
    .global \name
    .type \name, @function
\name:
    move  $t0, $ra
    move  $ra, $a0
    li    $v0, 0
    .word \op
    nop
    .global \name\()_link
\name\()_link:
    b     3f
    nop
2:
    li    $v0, 1
3:
    sw    $ra, 0($a1)
    jr    $t0
    nop
    .endm

    LINK_TEST bltzal_ra, 0x07f00003
    LINK_TEST bgezal_ra, 0x07f10003
