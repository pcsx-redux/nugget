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


.include "common/hardware/hwregs.inc"
.include "common/crt0/crt0.inc"

/* OpenBIOS copies the shell to 0x80030000 and calls it like a function, then
   boots the disc once it returns. psyqo's crt0 hands main()'s return value to
   pcsx_exit(), which pauses the emulator, so the shell has its own entry: the
   same bus and bss setup, then a tail call to shelloStart(), which returns
   straight to the BIOS through the $ra it was called with. */

    .section .start, "ax", @progbits
    .set noreorder
    .align 2
    .global _start
    .type _start, @function
_start:
    crt0_setup
    j     shelloStart
    nop
