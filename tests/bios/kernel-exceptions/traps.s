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

/* Exceptions, taken with a known value in every register. trapAfter gets the
   registers as they are when the program goes on. k0 is the only one an
   exception may change. */

    .set noreorder
    .set noat
    .section .text.traps, "ax", @progbits
    .align 2

    .macro known
    li    $t0, 0x32323232
    mthi  $t0
    li    $t0, 0x33333333
    mtlo  $t0
    li    $1, 0x01010101
    li    $2, 0x02020202
    li    $3, 0x03030303
    li    $4, 0x04040404
    li    $5, 0x05050505
    li    $6, 0x06060606
    li    $7, 0x07070707
    li    $8, 0x08080808
    li    $9, 0x09090909
    li    $10, 0x10101010
    li    $11, 0x11111111
    li    $12, 0x12121212
    li    $13, 0x13131313
    li    $14, 0x14141414
    li    $15, 0x15151515
    li    $16, 0x16161616
    li    $17, 0x17171717
    li    $18, 0x18181818
    li    $19, 0x19191919
    li    $20, 0x20202020
    li    $21, 0x21212121
    li    $22, 0x22222222
    li    $23, 0x23232323
    li    $24, 0x24242424
    li    $25, 0x25252525
    li    $27, 0x27272727
    li    $28, 0x28282828
    li    $29, 0x29292928
    li    $30, 0x30303030
    li    $31, 0x31313131
    .endm

/* Keeps what a C function has to leave alone, then goes on at k1. */
trapEnter:
    la    $k0, s_callerRegisters
    sw    $16, 0($k0)
    sw    $17, 4($k0)
    sw    $18, 8($k0)
    sw    $19, 12($k0)
    sw    $20, 16($k0)
    sw    $21, 20($k0)
    sw    $22, 24($k0)
    sw    $23, 28($k0)
    sw    $28, 32($k0)
    sw    $29, 36($k0)
    sw    $30, 40($k0)
    sw    $31, 44($k0)
    jr    $k1
    nop

trapLeave:
    la    $k0, trapAfter
    sw    $1, 4($k0)
    sw    $2, 8($k0)
    sw    $3, 12($k0)
    sw    $4, 16($k0)
    sw    $5, 20($k0)
    sw    $6, 24($k0)
    sw    $7, 28($k0)
    sw    $8, 32($k0)
    sw    $9, 36($k0)
    sw    $10, 40($k0)
    sw    $11, 44($k0)
    sw    $12, 48($k0)
    sw    $13, 52($k0)
    sw    $14, 56($k0)
    sw    $15, 60($k0)
    sw    $16, 64($k0)
    sw    $17, 68($k0)
    sw    $18, 72($k0)
    sw    $19, 76($k0)
    sw    $20, 80($k0)
    sw    $21, 84($k0)
    sw    $22, 88($k0)
    sw    $23, 92($k0)
    sw    $24, 96($k0)
    sw    $25, 100($k0)
    sw    $27, 108($k0)
    sw    $28, 112($k0)
    sw    $29, 116($k0)
    sw    $30, 120($k0)
    sw    $31, 124($k0)
    mfhi  $t0
    sw    $t0, 128($k0)
    mflo  $t0
    sw    $t0, 132($k0)
    la    $k0, s_callerRegisters
    lw    $16, 0($k0)
    lw    $17, 4($k0)
    lw    $18, 8($k0)
    lw    $19, 12($k0)
    lw    $20, 16($k0)
    lw    $21, 20($k0)
    lw    $22, 24($k0)
    lw    $23, 28($k0)
    lw    $28, 32($k0)
    lw    $29, 36($k0)
    lw    $30, 40($k0)
    lw    $31, 44($k0)
    nop
    jr    $ra
    nop

/* void name(void), with nameAt on the instruction that traps. */
    .macro trap name
    .global \name
    .type \name, @function
\name:
    la    $k1, 1f
    j     trapEnter
    nop
1:
    known
    .endm
    .macro trapEnd
    j     trapLeave
    nop
    .endm
    .macro at name
    .global \name\()At
\name\()At:
    .endm

    trap  trapBreak
    at    trapBreak
    break
    trapEnd

    trap  trapOverflow
    lui   $3, 0x7fff
    ori   $3, $3, 0xffff
    at    trapOverflow
    addi  $4, $3, 1
    trapEnd

    trap  trapReserved
    at    trapReserved
    .word 0xffffffff
    trapEnd

    trap  trapCoprocessor
    at    trapCoprocessor
    .word 0x4c000000    /* cop3 0, which SR does not enable */
    trapEnd

    trap  trapLoad
    li    $3, 1
    at    trapLoad
    lw    $4, 0($3)
    nop
    trapEnd

    trap  trapStore
    li    $3, 2
    at    trapStore
    sw    $4, 0($3)
    trapEnd

/* Waits for an interrupt whose handler sets g_go. */
    trap  trapInterrupt
    lui   $3, %hi(g_go)
1:  lw    $4, %lo(g_go)($3)
    nop
    beqz  $4, 1b
    nop
    li    $3, 0x03030303
    li    $4, 0x04040404
    trapEnd

/* System call 3 to the thread in g_otherThread, and back. */
    trap  trapThread
    lui   $5, %hi(g_otherThread)
    lw    $5, %lo(g_otherThread)($5)
    li    $4, 3
    syscall
    trapEnd

/* The other thread: other values everywhere, then back to g_mainThread. */
    .global otherThread
    .type otherThread, @function
otherThread:
    li    $t0, 0x7e7e7e7e
    mthi  $t0
    mtlo  $t0
    li    $1, 0x7e7e7e7e
    li    $2, 0x7e7e7e7e
    li    $3, 0x7e7e7e7e
    li    $6, 0x7e7e7e7e
    li    $7, 0x7e7e7e7e
    li    $8, 0x7e7e7e7e
    li    $9, 0x7e7e7e7e
    li    $10, 0x7e7e7e7e
    li    $11, 0x7e7e7e7e
    li    $12, 0x7e7e7e7e
    li    $13, 0x7e7e7e7e
    li    $14, 0x7e7e7e7e
    li    $15, 0x7e7e7e7e
    li    $16, 0x7e7e7e7e
    li    $17, 0x7e7e7e7e
    li    $18, 0x7e7e7e7e
    li    $19, 0x7e7e7e7e
    li    $20, 0x7e7e7e7e
    li    $21, 0x7e7e7e7e
    li    $22, 0x7e7e7e7e
    li    $23, 0x7e7e7e7e
    li    $24, 0x7e7e7e7e
    li    $25, 0x7e7e7e7e
    li    $27, 0x7e7e7e7e
    li    $28, 0x7e7e7e7e
    li    $29, 0x7e7e7e7e
    li    $30, 0x7e7e7e7e
    li    $31, 0x7e7e7e7e
    lui   $5, %hi(g_mainThread)
    lw    $5, %lo(g_mainThread)($5)
    li    $4, 3
    syscall
1:  b     1b
    nop

/* Where HookEntryInt sends the kernel: keeps the registers in hookRegisters,
   calls hookCalled(), and leaves with ReturnFromException. */
    .global hookEntry
    .type hookEntry, @function
hookEntry:
    la    $k0, hookRegisters
    sw    $2, 8($k0)
    sw    $16, 64($k0)
    sw    $17, 68($k0)
    sw    $18, 72($k0)
    sw    $19, 76($k0)
    sw    $20, 80($k0)
    sw    $21, 84($k0)
    sw    $22, 88($k0)
    sw    $23, 92($k0)
    sw    $28, 112($k0)
    sw    $29, 116($k0)
    sw    $30, 120($k0)
    sw    $31, 124($k0)
    la    $sp, s_hookStack + 1000
    jal   hookCalled
    nop
    li    $t2, 0xb0
    jr    $t2
    li    $t1, 0x17

/* The two functions of an element: the first keeps its stack pointer and answers
   1, the second stores its arguments where the caller has to have room. */
    .global keepStackPointer
    .type keepStackPointer, @function
keepStackPointer:
    la    $t0, elementStackPointer
    sw    $sp, 0($t0)
    jr    $ra
    li    $v0, 1

    .global storeArguments
    .type storeArguments, @function
storeArguments:
    sw    $a0, 0($sp)
    sw    $a1, 4($sp)
    sw    $a2, 8($sp)
    jr    $ra
    sw    $a3, 12($sp)

/* A verifier that keeps the gp it was called with. */
    .global keepGlobalPointer
    .type keepGlobalPointer, @function
keepGlobalPointer:
    la    $t0, elementGlobalPointer
    sw    $gp, 0($t0)
    jr    $ra
    li    $v0, 0

    .section .bss.traps, "aw", @nobits
    .align 3
s_hookStack:       .space 1024
s_callerRegisters: .space 48
    .global trapAfter
trapAfter:         .space 136
    .global hookRegisters
hookRegisters:     .space 128
    .global elementStackPointer
elementStackPointer: .space 4
    .global elementGlobalPointer
elementGlobalPointer: .space 4
