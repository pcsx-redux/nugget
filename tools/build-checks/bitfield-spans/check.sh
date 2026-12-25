#!/bin/sh
# get() and set() find a field of a BitField by its type, so the compiler has to refuse
# them for a span type that is there twice, with a message that helps. A type that is
# there twice and not accessed, such as padding, has to compile.
cd "$(dirname "$0")" || exit 1
PREFIX=${PREFIX:-mipsel-none-elf}
status=0

compile() { $PREFIX-g++ -std=c++20 -ffreestanding -fsyntax-only -I../../.. "$@" bitfield-spans.cpp; }

if ! compile; then
    echo "FAIL: different spans, or repeated padding, do not compile"
    status=1
fi
for n in 1 2 3; do
    if compile -DDUPLICATE=$n > duplicate.log 2>&1; then
        echo "FAIL: duplicate spans, case $n, compile"
        status=1
    elif ! grep -q 'needs its own type' duplicate.log; then
        echo "FAIL: duplicate spans, case $n, fail without the message:"
        cat duplicate.log
        status=1
    fi
done

rm -f duplicate.log
[ $status -eq 0 ] && echo "bitfield-spans: OK"
exit $status
