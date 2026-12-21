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

/* The startup code every crt0 here shares. The includer sets noreorder, and
   includes common/hardware/hwregs.inc first. */

/* COP2 on, DEV8 at least 8 wide, bss cleared. Clobbers $t0-$t2 only. */
.macro crt0_setup
    # Not every loader leaves COP2 on, and constructors may already use the GTE.
    mfc0  $t0, $12
    lui   $t1, 0x4000
    or    $t0, $t1
    mtc0  $t0, $12

    lw    $t2, SBUS_DEV8_CTRL
    lui   $t0, 8
    lui   $t1, 1
1:
    bge   $t2, $t0, 2f
    nop
    b     1b
    add   $t2, $t1
2:
    sw    $t2, SBUS_DEV8_CTRL

    la    $t0, __bss_start
    la    $t1, __bss_end

    beq   $t0, $t1, 4f
    nop

3:
    sw    $0, 0($t0)
    addiu $t0, 4
    bne   $t0, $t1, 3b
    nop
4:
.endm

/* Jumps to entry(argc, argv), with $ra still the loader's. */
.macro crt0_enter entry
    # With args.c linked, argc and argv come from the PCDRV host. The
    # loader's return address is kept across the call, for main to return to.
    la    $t0, __crt0_args
    beqz  $t0, 1f
    nop
    addiu $sp, $sp, -24
    # Not in the delay slot: jalr has already written the new $ra by then.
    sw    $ra, 20($sp)
    jalr  $t0
    nop
    lw    $ra, 20($sp)
    addiu $sp, $sp, 24
    move  $a0, $v0
    lw    $a1, __crt0_argv
    j     \entry
    nop

1:
    la    $a1, _mainargv
    j     \entry
    li    $a0, 1

    .weak __crt0_args
    .weak __crt0_argv

    .section .rodata, "a", @progbits
    .align 2
_mainargv:
    .word _progname
    .word 0
_progname:
    .string "PSX.EXE"
.endm
