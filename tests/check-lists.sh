#!/bin/bash
# Every test directory has to be in both run lists, run-emulator.sh and
# .github/scripts/hwfarm.js, as a test or as a skip, and needs a row in the
# README.md of its group: | [`name`](name/) | ... That is the first one found
# going up from the test, and `name` is the directory below it, so one row can
# stand for a directory of small programs. This compares all of them with the
# Makefiles, so it needs no toolchain and no build.

set -eu
cd "$(dirname "$0")/.."

wanted=$(for m in $(find tests -name Makefile ! -path tests/Makefile); do
    target=$(sed -n 's/^TARGET *[:?]*= *//p' "$m")
    [ -n "$target" ] || { echo "$m has no TARGET" >&2; exit 1; }
    d=${m%/Makefile}
    echo "${d#tests/}/$target"
done | sort)
[ -n "$wanted" ] || { echo "no test found under tests/" >&2; exit 1; }

fail=0
compare() {
    local list=$1 have
    have=$(sort -u)
    while read -r t; do echo "tests/$t.ps-exe is not listed in $list"; fail=1; done \
        < <(comm -23 <(echo "$wanted") <(echo "$have"))
    while read -r t; do echo "$list lists tests/$t.ps-exe, which no Makefile builds"; fail=1; done \
        < <(comm -13 <(echo "$wanted") <(echo "$have"))
}

emulator=$(tests/run-emulator.sh --list)
farm=$(node .github/scripts/hwfarm.js list)
compare tests/run-emulator.sh <<< "$emulator"
compare .github/scripts/hwfarm.js <<< "$farm"

described=$(while read -r t; do
    d=${t%/*}
    while [[ $d == */* ]]; do
        name=${d##*/} d=${d%/*}
        [ -f "tests/$d/README.md" ] && { echo "$d $name"; break; }
    done
    [[ $d == */* || -f "tests/$d/README.md" ]] || echo "- ${t%/*}"
done <<< "$wanted" | sort -u)
while read -r t; do echo "tests/$t is in a group without a README.md"; fail=1; done \
    < <(sed -n 's/^- //p' <<< "$described")
while read -r group; do
    readme=tests/$group/README.md
    tests=$(sed -n "s|^$group \(.*\)|\1|p" <<< "$described")
    rows=$(sed -n 's/^| \[`\([^`]*\)`\](\1\/) |.*/\1/p' "$readme" | sort)
    while read -r t; do echo "tests/$group/$t has no row in $readme"; fail=1; done \
        < <(comm -23 <(echo "$tests") <(echo "$rows"))
    while read -r t; do echo "$readme has a row for $t, which is no test, or has it twice"; fail=1; done \
        < <(comm -13 <(echo "$tests") <(echo "$rows"))
done < <(sed '/^- /d; s/ .*//' <<< "$described" | sort -u)

[ $fail -eq 0 ] && echo "$(echo "$wanted" | wc -l) tests, all in both lists and in a README.md"
exit $fail
