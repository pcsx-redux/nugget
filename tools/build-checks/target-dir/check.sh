#!/bin/sh
# TARGET can name a directory that does not exist yet, as in a fresh clone, and a
# second make has nothing to do.
cd "$(dirname "$0")" || exit 1
status=0

# The arguments are what make is given, then the files it has to write.
check() {
    args=$1
    shift
    rm -rf out
    # Not quoted: these are several arguments.
    if ! make -j4 $args > first.log 2>&1; then
        echo "FAIL: make $args does not build:"
        cat first.log
        status=1
        return
    fi
    for f in "$@"; do
        [ -s "$f" ] || { echo "FAIL: make $args did not write $f"; status=1; }
    done
    make $args > second.log 2>&1
    if [ "$(grep -v "Nothing to be done for 'all'" second.log)" ]; then
        echo "FAIL: a second make $args does something:"
        cat second.log
        status=1
    fi
}

unset MAKEFLAGS MAKELEVEL
LC_ALL=C
export LC_ALL
check "TARGET=out/a" out/a.elf out/a.map out/a.ps-exe
check "TARGET=out/deep/er/a" out/deep/er/a.elf out/deep/er/a.map out/deep/er/a.ps-exe
check "TARGET=a BINDIR=out/" out/a.elf out/a.map out/a.ps-exe
check "TARGET=sub/a BINDIR=out/" out/sub/a.elf out/sub/a.map out/sub/a.ps-exe
check "-f Makefile.own" out/a.elf out/a.map out/a.ps-exe
grep -h 'warning: .*recipe' first.log second.log && { echo "FAIL: warnings next to a project's own rule"; status=1; }

rm -rf out
make -s clean > /dev/null
rm -f first.log second.log
[ $status -eq 0 ] && echo "target-dir: OK"
exit $status
