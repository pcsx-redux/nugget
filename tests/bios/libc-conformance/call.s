    .set noreorder
    .section .text.bioscall, "ax", @progbits
    .align 2
    .global bioscall
/* uint32_t bioscall(uint32_t table, uint32_t index, a, b, c, d, e) */
bioscall:
    addiu $sp, $sp, -32
    sw    $ra, 28($sp)
    move  $t2, $a0
    move  $t1, $a1
    move  $a0, $a2
    move  $a1, $a3
    lw    $a2, 48($sp)
    lw    $a3, 52($sp)
    lw    $t0, 56($sp)
    jalr  $t2
    sw    $t0, 16($sp)
    lw    $ra, 28($sp)
    addiu $sp, $sp, 32
    jr    $ra
    nop
