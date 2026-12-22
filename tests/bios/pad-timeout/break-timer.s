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

/* Records timer 2 each time the CPU reaches the next address listed in
   g_breakState, using the hardware execution breakpoint. Vector code written
   to 80000040h jumps here. An entry can name another address to go on from;
   SIO0 CTRL is then loaded from g_breakState too. The list of addresses ends
   with a 0, which turns the breakpoint off. */

    .set push
    .set noreorder
    .set noat

    .section .text.breakTimer, "ax", @progbits
    .globl breakTimer
    .type breakTimer, @function
breakTimer:
    lui   $k0, 0xbf80
    lhu   $k1, 0x1120($k0)
    lui   $k0, %hi(g_breakState)
    addiu $k0, %lo(g_breakState)
    sw    $t0, 0($k0)
    sw    $t1, 4($k0)
    lw    $t0, 8($k0)           /* index * 4 */
    nop
    addu  $t1, $k0, $t0
    sw    $k1, 16($t1)          /* time */
    lw    $k1, 80($t1)          /* where to go on */
    addiu $t0, 4
    sw    $t0, 8($k0)
    bnez  $k1, 1f
    lw    $t0, 12($k0)
    b     2f
    mfc0  $k1, $14
1:
    lui   $k0, 0xbf80
    sh    $t0, 0x104a($k0)      /* SIO0 CTRL */
    lui   $k0, %hi(g_breakState)
    addiu $k0, %lo(g_breakState)
2:
    lw    $t0, 52($t1)          /* next address */
    nop
    mtc0  $t0, $3
    lui   $t1, 0xe180
    bnez  $t0, 3f
    nop
    move  $t1, $0
3:
    mtc0  $t1, $7
    lw    $t0, 0($k0)
    lw    $t1, 4($k0)
    nop
    jr    $k1
    rfe
    .size breakTimer, .-breakTimer

    .set pop
