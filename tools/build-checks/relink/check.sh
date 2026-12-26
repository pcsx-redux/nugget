#!/bin/sh
# A program using psyqo, its Lua or the test library is not linked again when
# nothing changed, and is when a source of one of them did. Neither is the
# OpenBIOS image. TARGET, TYPE and BINDIR given to make are the program's, and
# leave the libraries as they are. Takes built directories, so it runs after the
# builds.
cd "$(dirname "$0")/../../.." || exit 1
status=0
log=$(mktemp) || exit 1
trap 'rm -f "$log"' EXIT

build() { make -C "$1" all > "$log" 2>&1 || { echo "FAIL: $1 does not build"; cat "$log"; exit 1; }; }
linked() { grep -q -- ' -o [^ ]*\.elf ' "$log"; }

for d in psyqo-paths/examples/cdrom-loader tests/psyqo/lua openbios; do
    # Directories sharing a source with other flags compile it again.
    build $d
    build $d
    linked && { echo "FAIL: $d is linked again with nothing changed"; status=1; }
done

for f in psyqo/src/kernel.cpp psyqo/snitch/snitch-impl.cpp psyqo-lua/src/lua.cpp; do
    touch $f
    build tests/psyqo/lua
    linked || { echo "FAIL: tests/psyqo/lua is not linked again after a change of $f"; status=1; }
done
touch psyqo-paths/src/cdrom-loader.cpp
build psyqo-paths/examples/cdrom-loader
linked || { echo "FAIL: cdrom-loader is not linked again after a change of psyqo-paths"; status=1; }

named="TARGET=named TYPE=cpe BINDIR=out/"
outs="psyqo/out psyqo/snitch/out psyqo-lua/out psyqo-paths/out"
rm -rf $outs
for d in psyqo-paths/examples/cdrom-loader tests/psyqo/lua; do
    make -C $d $named all > "$log" 2>&1
    [ -s $d/out/named.cpe ] || { echo "FAIL: $d does not build with $named"; tail -n 5 "$log"; status=1; }
    # The libraries built before are still there, so the program links anyway.
    for out in $outs; do
        [ ! -e $out ] || { echo "FAIL: make $named in $d builds a library into $out"; status=1; rm -rf $out; }
    done
    # Only printed, to keep the libraries.
    make -n -C $d $named clean > "$log" 2>&1
    case $d in
        psyqo-paths/*) libraries="libpsyqo.a libpsyqo-paths.a" ;;
        *) libraries="libpsyqo.a libpsyqo-lua.a libsnitch.a" ;;
    esac
    for lib in $libraries; do
        grep -q "^rm .* $lib" "$log" || { echo "FAIL: make $named clean in $d leaves $lib"; status=1; }
    done
    rm -rf $d/out $d/out_named.link.dep $d/named-suite-name.o
done

[ $status -eq 0 ] && echo "relink: OK"
exit $status
