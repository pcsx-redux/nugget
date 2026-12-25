#!/bin/sh
# Random calls to the allocator of common/libc against a model, built for this
# machine with the sanitizers, and once more with the checks of ALLOC_DEBUG.
# usage: check.sh [seeds] [steps for each]
cd "$(dirname "$0")" || exit 1
HOSTCC=${HOSTCC:-cc}
status=0

for define in RELEASE ALLOC_DEBUG; do
    # -I. comes first: it has host versions of two hardware headers.
    $HOSTCC -g -O1 -Wall -Wno-builtin-declaration-mismatch -Wno-unused-function \
        -fsanitize=address,undefined -fno-sanitize-recover=all -D$define \
        -I. -I../../.. -o alloc-host host.c ../../../tests/libc/alloc/fuzz.c || exit 1
    ./alloc-host "$@" || { echo "FAIL: $define"; status=1; }
done

rm -f alloc-host
[ $status -eq 0 ] && echo "alloc: OK"
exit $status
