#!/bin/sh
# A program using psyqo, its Lua or the test library is not linked again when
# nothing changed, and is when a source of one of them did. Neither is the
# OpenBIOS image. Takes built directories, so it runs after the builds.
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

[ $status -eq 0 ] && echo "relink: OK"
exit $status
