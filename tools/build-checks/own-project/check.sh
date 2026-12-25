#!/bin/sh
# A project of its own that includes common.mk: its sources can be renamed, a
# header rebuilds the assembly that includes it, make clean only removes what
# make made, and a path with a space is an error that says so.
nugget=$(cd "$(dirname "$0")/../../.." && pwd) || exit 1
status=0
tmp=$(mktemp -d) || exit 1
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*"; status=1; }
build() { make "$@" all > "$tmp/log" 2>&1 || { fail "make $* does not build $what"; cat "$tmp/log"; }; }
settled() { build "$@"; grep -q 'Nothing to be done' "$tmp/log" || { fail "make $* works again $what"; cat "$tmp/log"; }; }

mkdir "$tmp/project"
cd "$tmp/project" || exit 1
printf 'TARGET = own\nTYPE = library\nSRCS ?= a.c b.S\ninclude %s/common.mk\n' "$nugget" > Makefile
echo 'int a;' > a.c
echo '#define VALUE 1' > b.h
printf '#include "b.h"\n.word VALUE\n' > b.S
what="at first"
build
settled

what="after a change of a header"
echo '#define VALUE 2' > b.h
build
grep -q 'b\.S' "$tmp/log" || fail "b.S is not assembled again $what"
settled

for to in cpp cc s S c; do
    what="after a.${from:-c} became a.$to"
    mv a."${from:-c}" a.$to
    # Every one of these is a comment or nothing in assembly too.
    echo '/**/' > a.$to
    build SRCS="a.$to b.S"
    settled SRCS="a.$to b.S"
    from=$to
done

touch libvendor.a prebuilt.ps-exe prebuilt.elf prebuilt.map
make clean > "$tmp/log" 2>&1 || { fail "make clean"; cat "$tmp/log"; }
left=$(echo *)
[ "$left" = "Makefile a.c b.S b.h libvendor.a prebuilt.elf prebuilt.map prebuilt.ps-exe" ] || fail "make clean leaves $left"

mkdir "$tmp/my project"
cd "$tmp/my project" || exit 1
ln -s "$nugget" nugget
for mk in common.mk psyqo/psyqo.mk psyqo/snitch.mk psyqo-lua/psyqo-lua.mk psyqo-paths/psyqo-paths.mk; do
    printf 'TARGET = own\nTYPE = ps-exe\nSRCS =\ninclude nugget/%s\n' $mk > Makefile
    make -n clean > "$tmp/log" 2>&1 && fail "$mk: make works in a path with a space"
    grep -q 'path with a space' "$tmp/log" || { fail "$mk: the error does not name the space in the path"; cat "$tmp/log"; }
done

[ $status -eq 0 ] && echo "own-project: OK"
exit $status
