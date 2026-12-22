#!/bin/sh
# What a fast critical section protects has to stay inside it: once the two
# functions are inlined, the variable still has to be loaded and stored between
# each pair of writes to the status register, not kept in a register across.
cd "$(dirname "$0")" || exit 1
PREFIX=${PREFIX:-mipsel-none-elf}
status=0

# At -Os the functions stay calls, so only an -O3 build shows it.
rm -f critical-section.o
make -s critical-section.o BUILD=ReleaseFast || exit 1
$PREFIX-objdump -d --no-show-raw-insn critical-section.o > code.log
awk '
    $2 == "mtc0" { inside = !inside; writes++ }
    $2 == "lw" || $2 == "sw" { if (inside) in_section++; else outside++ }
    END { exit !(writes == 4 && in_section == 4 && outside == 0) }' code.log || {
    echo "FAIL: memory accesses moved out of the critical section"
    cat code.log
    status=1
}

# Not make clean, which also cleans libpsyqo.
rm -f critical-section.o critical-section.dep critical-section.flags.dep code.log
[ $status -eq 0 ] && echo "critical-section: OK"
exit $status
