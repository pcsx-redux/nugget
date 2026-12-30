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
    .section .ramtext, "ax", @progbits
    .align 2
    .global waitForAck
    .type waitForAck, @function

/* int waitForAck();

   Waits for the /ACK of a controller, which sets bit 7 of I_STAT. Returns
   nonzero once it came, or 0 after about 2550 cycles, 75 us. That is how long
   the retail kernel waits (tests/bios/pad-timeout), and there are controllers
   and adaptors that need most of it.

   In assembly because the length of the loop is the point of it. A turn takes
   15 cycles from the instruction cache, measured on SCPH-1000, 5501 and 7001
   with tests/bios/ack-wait. */
waitForAck:
    lui   $a0, 0x1f80
    li    $v1, 169

waitForAckLoop:
    lw    $v0, 0x1070($a0)
    nop
    andi  $v0, 0x80
    bnez  $v0, waitForAckExit
    addiu $v1, -1
    nop
    nop
    nop
    nop
    bnez  $v1, waitForAckLoop
    nop

waitForAckExit:
    jr    $ra
    nop
