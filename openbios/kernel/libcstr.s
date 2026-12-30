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

/* The string and number functions of the A0 table that leave their argument
   registers in a regular state on retail, with the values they leave there. As
   measured: the pointers are past the last byte done, or on the one found, a2
   is what is left of the count, and a call that needs no register for its work
   leaves its arguments alone. Games count on it: Ready 2 Rumble Boxing (Europe)
   uses the a0 it had before rand after it. */

    .set push
    .set noreorder
    .section .text, "ax", @progbits
    .align 2

returnNull:
    jr    $ra
    move  $v0, $0

/* int psxabs(int j) */
    .global psxabs
    .type psxabs, @function
psxabs:
    bgez  $a0, 1f
    move  $v0, $a0
    subu  $v0, $0, $a0
1:  jr    $ra
    nop

/* char *psxstrcat(char *dst, const char *src) */
    .global psxstrcat
    .type psxstrcat, @function
psxstrcat:
    beqz  $a0, returnNull
    nop
    beqz  $a1, returnNull
    move  $v0, $a0
1:  lb    $t6, 0($a0)
    nop
    bnez  $t6, 1b
    addiu $a0, 1
    b     copyString
    addiu $a0, -1

/* char *psxstrcpy(char *dst, const char *src) */
    .global psxstrcpy
    .type psxstrcpy, @function
psxstrcpy:
    beqz  $a0, returnNull
    nop
    beqz  $a1, returnNull
    move  $v0, $a0
copyString:
    lb    $t6, 0($a1)
    addiu $a1, 1
    sb    $t6, 0($a0)
    bnez  $t6, copyString
    addiu $a0, 1
    jr    $ra
    nop

/* char *psxstrncat(char *dst, const char *src, int n)
   A count of zero or less appends nothing. */
    .global psxstrncat
    .type psxstrncat, @function
psxstrncat:
    beqz  $a0, returnNull
    nop
    beqz  $a1, returnNull
    move  $v0, $a0
1:  lb    $t6, 0($a0)
    nop
    bnez  $t6, 1b
    addiu $a0, 1
    addiu $a0, -1
2:  lb    $t6, 0($a1)
    addiu $a1, 1
    beqz  $t6, 3f
    nop
    addiu $a2, -1
    bltz  $a2, 4f
    nop
    sb    $t6, 0($a0)
    b     2b
    addiu $a0, 1
3:  addiu $a0, 1
    jr    $ra
    sb    $0, -1($a0)
4:  jr    $ra
    sb    $0, 0($a0)

/* int psxstrcmp(const char *s1, const char *s2)
   Compares bytes sign-extended (a high-bit byte is negative) and returns
   c1 - c2. (NULL, s) is -1, (s, NULL) is 1, (NULL, NULL) is 0. */
    .global psxstrcmp
    .type psxstrcmp, @function
psxstrcmp:
    beqz  $a0, compareNull
    nop
    beqz  $a1, returnOne
    nop
1:  lb    $v1, 0($a0)
    lb    $t6, 0($a1)
    addiu $a0, 1
    bne   $v1, $t6, 2f
    addiu $a1, 1
    bnez  $v1, 1b
    nop
    jr    $ra
    move  $v0, $0
2:  addiu $a0, -1
    addiu $a1, -1
    jr    $ra
    subu  $v0, $v1, $t6

compareNull:
    beqz  $a1, returnNull
    nop
    jr    $ra
    li    $v0, -1

returnOne:
    jr    $ra
    li    $v0, 1

/* int psxstrncmp(const char *s1, const char *s2, int n) */
    .global psxstrncmp
    .type psxstrncmp, @function
psxstrncmp:
    beqz  $a0, compareNull
    nop
    beqz  $a1, returnOne
    addiu $a2, -1
1:  bltz  $a2, returnNull
    nop
    lb    $v1, 0($a0)
    lb    $t6, 0($a1)
    nop
    bne   $v1, $t6, 2f
    subu  $v0, $v1, $t6
    addiu $a0, 1
    addiu $a1, 1
    bnez  $v1, 1b
    addiu $a2, -1
    addiu $a2, 1
2:  jr    $ra
    nop

/* char *psxstrncpy(char *dst, const char *src, int n)
   A negative count copies nothing. a3 is the last character copied. */
    .global psxstrncpy
    .type psxstrncpy, @function
psxstrncpy:
    beqz  $a0, returnNull
    nop
    beqz  $a1, returnNull
    nop
    blez  $a2, 3f
    move  $v0, $a0
    addu  $t7, $a0, $a2
1:  lb    $a3, 0($a1)
    addiu $a1, 1
    sb    $a3, 0($a0)
    addiu $a0, 1
    beq   $a0, $t7, 3f
    nop
    bnez  $a3, 1b
    nop
2:  addiu $a0, 1
    bne   $a0, $t7, 2b
    sb    $0, -1($a0)
3:  jr    $ra
    nop

/* int psxstrlen(const char *s) */
    .global psxstrlen
    .type psxstrlen, @function
psxstrlen:
    beqz  $a0, returnNull
    addiu $v1, $a0, 1
1:  lb    $t6, 0($a0)
    nop
    bnez  $t6, 1b
    addiu $a0, 1
    jr    $ra
    subu  $v0, $a0, $v1

/* char *psxindex(const char *s, int c), also strchr */
    .global psxindex
    .type psxindex, @function
psxindex:
    sll   $a1, 24
    beqz  $a0, returnNull
    sra   $a1, 24
1:  lb    $t6, 0($a0)
    nop
    beq   $t6, $a1, 2f
    nop
    bnez  $t6, 1b
    addiu $a0, 1
    jr    $ra
    move  $v0, $0
2:  jr    $ra
    move  $v0, $a0

/* char *psxrindex(const char *s, int c), also strrchr
   a0 is before the string when the character is not in it. */
    .global psxrindex
    .type psxrindex, @function
psxrindex:
    sll   $a1, 24
    beqz  $a0, returnNull
    sra   $a1, 24
    addiu $t7, $a0, -1
    move  $v0, $0
1:  lb    $t6, 0($a0)
    nop
    bne   $t6, $a1, 2f
    nop
    move  $v0, $a0
    move  $t7, $a0
2:  bnez  $t6, 1b
    addiu $a0, 1
    jr    $ra
    move  $a0, $t7

/* int psxtoupper(int c), int psxtolower(int c)
   Only the low byte counts, and it comes back sign-extended. For some bytes from
   0x80 up retail returns something else, which is not a contract. */
    .global psxtoupper
    .type psxtoupper, @function
psxtoupper:
    sll   $a0, 24
    sra   $a0, 24
    addiu $t6, $a0, -'a'
    sltiu $t6, 26
    beqz  $t6, 1f
    nop
    addiu $a0, -0x20
1:  jr    $ra
    move  $v0, $a0

    .global psxtolower
    .type psxtolower, @function
psxtolower:
    sll   $a0, 24
    sra   $a0, 24
    addiu $t6, $a0, -'A'
    sltiu $t6, 26
    beqz  $t6, 1f
    nop
    addiu $a0, 0x20
1:  jr    $ra
    move  $v0, $a0

/* int psxbcmp(const void *s1, const void *s2, int n), also memcmp
   Returns the difference of the bytes one position PAST the first mismatch, not
   of the mismatching bytes themselves, and 0 for a NULL operand or a
   non-positive length (psx-spx memory-fill-copy-compare-slow.md). */
    .global psxbcmp
    .type psxbcmp, @function
psxbcmp:
    beqz  $a0, returnNull
    nop
    beqz  $a1, returnNull
    addiu $a2, -1
1:  bltz  $a2, returnNull
    nop
    lbu   $t6, 0($a0)
    lbu   $t7, 0($a1)
    addiu $a0, 1
    bne   $t6, $t7, 2f
    addiu $a1, 1
    b     1b
    addiu $a2, -1
2:  lbu   $t6, 0($a0)
    lbu   $t7, 0($a1)
    jr    $ra
    subu  $v0, $t6, $t7

/* const void *psxmemchr(const void *s, int c, int n) */
    .global psxmemchr
    .type psxmemchr, @function
psxmemchr:
    beqz  $a0, returnNull
    andi  $a1, 0xff
1:  blez  $a2, returnNull
    addiu $a2, -1
    lbu   $t6, 0($a0)
    addiu $a0, 1
    bne   $t6, $a1, 1b
    nop
    addiu $a2, -1
    jr    $ra
    addiu $v0, $a0, -1

/* uint32_t psxrand(void)
   v1 is the new seed. */
    .global psxrand
    .type psxrand, @function
psxrand:
    lui   $t7, %hi(s_currentSeed)
    lw    $v1, %lo(s_currentSeed)($t7)
    li    $t6, 1103515245
    multu $v1, $t6
    mflo  $v1
    addiu $v1, 12345
    sw    $v1, %lo(s_currentSeed)($t7)
    srl   $v0, $v1, 16
    jr    $ra
    andi  $v0, 0x7fff

/* void psxsrand(uint32_t seed) */
    .global psxsrand
    .type psxsrand, @function
psxsrand:
    lui   $t7, %hi(s_currentSeed)
    jr    $ra
    sw    $a0, %lo(s_currentSeed)($t7)

    .set pop

    .section .bss
    .align 2
s_currentSeed:
    .space 4
