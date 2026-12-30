#!/bin/bash
# monitorFindSlot() has to give up on a 0x80 vector it does not know without
# looking for the handler at address 0: the compiler knows that access is
# undefined and ends it in a `break`. Compiles slot.c and fails if a load from
# 6Ch or a `break` is left in it.
#
#   check.sh [compiler prefix, default mipsel-none-elf]
set -eu
prefix=${1:-mipsel-none-elf}
here=$(cd "$(dirname "$0")" && pwd)
obj=$(mktemp)
trap 'rm -f "$obj"' EXIT
rc=0
for opt in -Os -O2 -O3; do
    "$prefix-gcc" -march=mips1 -mabi=32 -EL -msoft-float -mno-shared -mno-abicalls -ffreestanding -fno-builtin -G0 \
        -Wno-attributes $opt -I"$here/../../.." -DMONITOR_LINK_SIO1 -c "$here/slot.c" -o "$obj"
    code=$("$prefix-objdump" -d "$obj")
    grep -q '<findSlot>:' <<< "$code"
    if grep -E '108\(zero\)|break' <<< "$code"; then
        echo "FAIL $opt: monitorFindSlot reads the handler at address 0"
        rc=1
    else
        echo "PASS $opt"
    fi
done
exit $rc
