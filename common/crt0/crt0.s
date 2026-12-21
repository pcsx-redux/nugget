/*

MIT License

Copyright (c) 2019 PCSX-Redux authors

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

    .section .start, "ax", @progbits
    .set noreorder
    .align 2
    .global main
    .global _start
    .type _start, @function

_start:
.ifdef MONITOR_PLATFORM_SYS573
    # The System 573 monitor loader, launched by whatever program: DEV0 (the
    # 573's own registers, its watchdog among them) at its usual base and
    # timing, and one watchdog clear, before the stack or bss is touched.
    li    $t0, 0x1f000000
    sw    $t0, SBUS_DEV0_ADDR
    li    $t0, 0x24173f47
    sw    $t0, SBUS_DEV0_CTRL
    lui   $t0, 0x1f5c
    sh    $0, 0($t0)
.endif
    crt0_setup
    crt0_enter main
