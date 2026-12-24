#!/bin/sh
# No GTE command in the delay slot of a jump or a branch. An interrupt landing
# on a command finds it already executed, and the handler returns past it by
# looking at the instruction EPC points at. In a delay slot EPC points at the
# jump, so the command would run a second time.
cd "$(dirname "$0")" || exit 1
PREFIX=${PREFIX:-mipsel-none-elf}
status=0

# Every macro of the header that issues a command is in inline-n.c, and issues
# the one opcodes.txt has for it. The _b macros only leave the nops out.
awk '/^#define/ { split($2, name, "(") } /"[^"]*cop2 / { print name[1] }' \
    ../../../psyq/include/inline_n.h > macros.log
for m in $(cat macros.log); do
    grep -q "^CHECK($m[,)]" inline-n.c || { echo "FAIL: $m is not in inline-n.c"; status=1; }
    grep -q "^${m%_b} " opcodes.txt || { echo "FAIL: $m is not in opcodes.txt"; status=1; }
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
        [ $obj = inline-n.o ] || continue
        awk -v build="$build" '
            FNR == NR { if (!/^#/) want[$1] = want[$1 "_b"] = $2; next }
            /^[0-9a-f]+ </ { name = $2; sub(/Return>:$/, "", name); sub(/^</, "", name); next }
            ($2 == "c2" || $2 == "cop2") && name in want {
                got = $3; sub(/^0x0*/, "", got); sub(/^0*/, "", want[name])
                if (got != want[name]) { print "FAIL: " build ": " name " issues " got ", expected " want[name]; bad++ }
                seen[name] = 1
            }
            END {
                for (n in want) if (!(n in seen)) { print "FAIL: " build ": no command found for " n; bad++ }
                exit bad != 0
            }' opcodes.txt code.log || status=1
    done
done

# Not make clean, which also cleans libpsyqo.
rm -f kernels.o kernels.dep kernels.flags.dep inline-n.o inline-n.dep inline-n.flags.dep code.log macros.log
[ $status -eq 0 ] && echo "cop2-delay-slot: OK"
exit $status
