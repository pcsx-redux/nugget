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

    .section .text.psyqoMonitorA0, "ax", @progbits
    .set push
    .set noreorder
    .align 2
    .global psyqoMonitorA0
    .type psyqoMonitorA0, @function

/* The A0 calls that print, once the kernel is gone. The others return, as
   without the monitor. */
psyqoMonitorA0:
    li    $t0, 0x3f
    beq   $t1, $t0, .Lprintf
    li    $t0, 0x03
    beq   $t1, $t0, .Lwrite
    li    $t0, 0x3e
    beq   $t1, $t0, .Lputs
    nop
    jr    $ra
    nop
.Lprintf:
    j     psyqoPrintf
    nop
.Lwrite:
    j     psyqoMonitorWrite
    nop
.Lputs:
    j     psyqoMonitorPuts
    nop
    .set pop
    .size psyqoMonitorA0, . - psyqoMonitorA0
