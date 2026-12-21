# Minimal SIO1 loader, small enough to type in as cheat codes. It sits at
# 0x80000180 and uses relative branches only.
#
# Everything arrives last byte first: an 8-byte header (top, bottom), then the
# bytes from top - 1 down to bottom, which is both load address and entry
# point. The same loop reads both, the header going to the scratchpad.

    .set noreorder
    .set noat
    .text
    .global _start
    .type _start, @function

_start:
    mtc0  $0, $12            # interrupts off
    lui   $t0, 0x1f80        # scratchpad at +0, I/O at +0x1000
    li    $t1, 0x4e
    sh    $t1, 0x1058($t0)   # MODE: 8N1, x16
    li    $t1, 18
    sh    $t1, 0x105e($t0)   # BAUD: 2116800 / 18 = 117600
    li    $t1, 5
    sh    $t1, 0x105a($t0)   # CTRL: TX and RX on
    addiu $ra, $t0, 8        # $ra is the write pointer
    move  $a1, $t0           # $a1 is where the pass ends
loop:
    lhu   $t1, 0x1054($t0)   # STAT
    nop
    andi  $t1, $t1, 2        # RX FIFO not empty
    beqz  $t1, loop
    nop
    lbu   $t1, 0x1050($t0)
    addiu $ra, $ra, -1
    bne   $ra, $a1, loop
    sb    $t1, 0($ra)
    bne   $ra, $t0, flush    # the payload pass ends on bottom
    li    $t2, 0xa0
    lw    $ra, 0($t0)        # top
    b     loop
    lw    $a1, 4($t0)        # bottom
flush:
    jr    $t2                # FlushCache, returns into the payload
    li    $t1, 0x44
