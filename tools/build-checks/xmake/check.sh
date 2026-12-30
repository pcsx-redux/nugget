#!/bin/sh
# What a project of its own gets from xmake.lua: a PS-X EXE in release mode, the
# C++ startup code for C++ sources, a stack at the top of the RAM it asks for,
# and meshes with the normals of their faces. Needs xmake.
cd "$(dirname "$0")" || exit 1
PREFIX=${PREFIX:-mipsel-none-elf}
PATH="$HOME/.local/bin:$PATH"
XMAKE_ROOT=y
XMAKE_COLORTERM=nocolor
NUGGET=$(cd ../../.. && pwd)
export PATH XMAKE_ROOT XMAKE_COLORTERM NUGGET
status=0

fail() { echo "FAIL: $*"; status=1; }
tmp=$(mktemp -d) || exit 1
trap 'rm -rf "$tmp"' EXIT
cp main.cpp other.c triangle.obj "$tmp"
cp project.lua "$tmp/xmake.lua"
cd "$tmp" || exit 1

run() { xmake "$@" > log 2>&1; }
symbols() { $PREFIX-nm "$(find build -name "$1")"; }

run f -P . -m release -y || { cat log; exit 1; }
run build -P . plain || { fail "a C program does not build"; cat log; }
symbols plain.elf | grep -q ' cxxmain$' && fail "a C program has the C++ startup code"

# A counterclockwise triangle with the normal its file gives it, in 4.12.
mesh=$(find build -name triangle.psxm)
if [ -f "$mesh" ]; then
    normal=$(od -An -td2 -j"$(od -An -tu4 -j16 -N4 "$mesh" | tr -d ' ')" -N6 "$mesh" | tr -s ' ')
    [ "$normal" = " 0 0 4096" ] || fail "the normal of a face turned around is$normal, expected 0 0 4096"
else
    fail "no mesh was made"
fi

for name in before after; do
    rm -rf build
    run f -c -P . -m release -y
    if ! run build -P . $name.ps-exe; then
        fail "mode.release $name the nugget rule: no PS-X EXE"
        cat log
        # Debug mode strips nothing.
        rm -rf build
        run f -c -P . -m debug -y
        run build -P . $name.ps-exe || { cat log; continue; }
    fi
    exe=$(find build -name "$name.ps-exe")
    symbols $name.elf | grep -q ' cxxmain$' || fail "$name: a C++ program without the C++ startup code"
    sp=$(od -An -tx4 -j48 -N4 $exe | tr -d ' ')
    [ "$sp" = 807fff00 ] || fail "$name: with RAM_SIZE=8M the stack starts at $sp, expected 807fff00"
done

run build -P . fits || { fail "a stack reserve that fits does not link"; cat log; }
if run build -P . toobig; then
    fail "a program that leaves less than its stack reserve links"
elif ! grep -q __stack_reserve log; then
    fail "the error does not name __stack_reserve"
    cat log
fi

[ $status -eq 0 ] && echo "xmake: OK"
exit $status
