/* LWL/LWR/SWL/SWR for every addr&3, plus the pair and load-delay merges.
   Loads: uint32_t ld_<op><k>(uint32_t *base, uint32_t initial)
   Stores: void st_<op><k>(uint32_t *base, uint32_t value) */

    .set noreorder
    .set noat
    .section .text.lwlprobe, "ax", @progbits
    .align 2

.macro LD op, k
    .global ld_\op\k
ld_\op\k:
    move  $t0, $a1
    \op   $t0, \k($a0)
    nop
    jr    $ra
    move  $v0, $t0
.endm

.macro ST op, k
    .global st_\op\k
st_\op\k:
    \op   $a1, \k($a0)
    jr    $ra
    nop
.endm

/* lwl 3+k / lwr k back to back, read after one slot */
.macro PAIR k
    .global pair_lr\k
pair_lr\k:
    move  $t0, $a1
    lwl   $t0, 3+\k($a0)
    lwr   $t0, \k($a0)
    nop
    jr    $ra
    move  $v0, $t0
    .global pair_rl\k
pair_rl\k:
    move  $t0, $a1
    lwr   $t0, \k($a0)
    lwl   $t0, 3+\k($a0)
    nop
    jr    $ra
    move  $v0, $t0
/* read in the delay slot of the second load */
    .global pair_nd\k
pair_nd\k:
    move  $t0, $a1
    lwl   $t0, 3+\k($a0)
    lwr   $t0, \k($a0)
    move  $v0, $t0
    jr    $ra
    nop
.endm

/* lw of word 2 into rt, then lwl/lwr of word 0 with no slot between */
.macro AFTERLW op, k
    .global lw_\op\k
lw_\op\k:
    move  $t0, $a1
    lw    $t0, 8($a0)
    \op   $t0, \k($a0)
    nop
    jr    $ra
    move  $v0, $t0
.endm

    LD lwl, 0
    LD lwl, 1
    LD lwl, 2
    LD lwl, 3
    LD lwr, 0
    LD lwr, 1
    LD lwr, 2
    LD lwr, 3
    ST swl, 0
    ST swl, 1
    ST swl, 2
    ST swl, 3
    ST swr, 0
    ST swr, 1
    ST swr, 2
    ST swr, 3
    PAIR 0
    PAIR 1
    PAIR 2
    PAIR 3
    AFTERLW lwl, 1
    AFTERLW lwr, 1
    AFTERLW lwl, 2
    AFTERLW lwr, 2
