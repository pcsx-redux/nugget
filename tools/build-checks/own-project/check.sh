#!/bin/sh
# A project of its own that includes common.mk: its sources can be renamed, also
# by a mv that keeps their time, a
# header rebuilds the assembly that includes it, make clean only removes what
# make made, and only the path of nugget cannot have a space, which is an error
# that says so.
PREFIX=${PREFIX:-mipsel-none-elf}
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

# mv keeps the time, so the object of the old source is newer than the new one.
what="before a mv"
echo 'int twice(int x) { return 2 * x; }' > m.c
touch -d '1 hour ago' m.c
build SRCS=m.c
what="after mv m.c m.cpp"
mv m.c m.cpp
build SRCS=m.cpp
$PREFIX-nm m.o | grep -q ' _Z5twicei$' || fail "m.o is not made from m.cpp $what"
settled SRCS=m.cpp

for from in S s; do
    [ $from = S ] && to=s || to=S
    rm -f m.*
    what="before a mv"
    printf '.globl from_%s\nfrom_%s: nop\n' $from $from > m.$from
    cp m.$from "$tmp/source"
    touch -d '1 hour ago' m.$from
    build SRCS=m.$from
    what="after mv m.$from m.$to"
    mv m.$from m.$to
    build SRCS=m.$to
    settled SRCS=m.$to
    cmp -s m.$to "$tmp/source" || fail "make changed m.$to $what"
    [ ! -e m.$from ] || fail "make wrote a m.$from $what"
done
rm -f m.*

touch libvendor.a prebuilt.ps-exe prebuilt.elf prebuilt.map
make clean > "$tmp/log" 2>&1 || { fail "make clean"; cat "$tmp/log"; }
left=$(echo *)
[ "$left" = "Makefile a.c b.S b.h libvendor.a prebuilt.elf prebuilt.map prebuilt.ps-exe" ] || fail "make clean leaves $left"

mkdir "$tmp/my project"
cd "$tmp/my project" || exit 1
what="in a path with a space, with nugget outside of it"
echo 'int a;' > a.c
echo 'int b;' > b.c
printf 'TARGET = own\nTYPE = library\nSRCS = a.c b.c\ninclude %s/common.mk\n' "$nugget" > Makefile
build
settled
for mk in psyqo/psyqo.mk psyqo/snitch.mk psyqo-lua/psyqo-lua.mk psyqo-paths/psyqo-paths.mk; do
    printf 'TARGET = own\nTYPE = ps-exe\nSRCS = a.c\ninclude %s/%s\n' "$nugget" $mk > Makefile
    make -n clean > "$tmp/log" 2>&1 || { fail "$mk: make does not work $what"; cat "$tmp/log"; }
done
ln -s "$nugget" nugget
for mk in common.mk psyqo/psyqo.mk psyqo/snitch.mk psyqo-lua/psyqo-lua.mk psyqo-paths/psyqo-paths.mk; do
    printf 'TARGET = own\nTYPE = ps-exe\nSRCS =\ninclude nugget/%s\n' $mk > Makefile
    make -n clean > "$tmp/log" 2>&1 && fail "$mk: make works with nugget in a path with a space"
    grep -q 'path with a space' "$tmp/log" || { fail "$mk: the error does not name the space in the path"; cat "$tmp/log"; }
done

[ $status -eq 0 ] && echo "own-project: OK"
exit $status
