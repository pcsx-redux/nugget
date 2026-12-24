#!/bin/sh
# No GTE command in the delay slot of a jump or a branch. An interrupt landing
# on a command finds it already executed, and the handler returns past it by
# looking at the instruction EPC points at. In a delay slot EPC points at the
# jump, so the command would run a second time.
cd "$(dirname "$0")" || exit 1
PREFIX=${PREFIX:-mipsel-none-elf}
status=0

# Every macro of the header that issues a command is in inline-n.c.
awk '/^#define/ { split($2, name, "(") } /"[^"]*cop2 / { print name[1] }' \
    ../../../psyq/include/inline_n.h > macros.log
for m in $(cat macros.log); do
    grep -q "^CHECK($m[,)]" inline-n.c || { echo "FAIL: $m is not in inline-n.c"; status=1; }
done

for build in Release ReleaseFast; do
    for obj in kernels.o inline-n.o; do
        rm -f $obj
        make -s $obj BUILD=$build || { status=1; continue; }
        $PREFIX-objdump -dz --no-show-raw-insn $obj > code.log
        # Every jump and branch mnemonic starts with a j or a b, break aside.
        awk -v build="$build $obj" '
            /^[0-9a-f]+ </ { name = $2; slot = 0; next }
            $2 == "c2" || $2 == "cop2" {
                commands++
                if (slot) { print "FAIL: " build ": command in a delay slot in " name " " $0; bad++ }
            }
            $1 ~ /:$/ { slot = $2 ~ /^[jb]/ && $2 != "break" }
            END {
                if (commands < 100) { print "FAIL: " build ": only " commands + 0 " commands found"; bad++ }
                exit bad != 0
            }' code.log || status=1
    done
done

# Not make clean, which also cleans libpsyqo.
rm -f kernels.o kernels.dep kernels.flags.dep inline-n.o inline-n.dep inline-n.flags.dep code.log macros.log
[ $status -eq 0 ] && echo "cop2-delay-slot: OK"
exit $status
