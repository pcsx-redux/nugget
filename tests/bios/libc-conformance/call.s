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

    .global bioscallRegisters
/* void bioscallRegisters(uint32_t index, uint32_t registers[6])
   Calls an A0 function with registers v0, v1, a0, a1, a2, a3 from the array and
   puts back there what it leaves in them. */
bioscallRegisters:
    addiu $sp, $sp, -32
    sw    $ra, 28($sp)
    sw    $s0, 24($sp)
    move  $s0, $a1
    move  $t1, $a0
    lw    $v0, 0($s0)
    lw    $v1, 4($s0)
    lw    $a0, 8($s0)
    lw    $a1, 12($s0)
    lw    $a2, 16($s0)
    li    $t2, 0xa0
    jalr  $t2
    lw    $a3, 20($s0)
    sw    $v0, 0($s0)
    sw    $v1, 4($s0)
    sw    $a0, 8($s0)
    sw    $a1, 12($s0)
    sw    $a2, 16($s0)
    sw    $a3, 20($s0)
    lw    $ra, 28($sp)
    lw    $s0, 24($sp)
    jr    $ra
    addiu $sp, $sp, 32
