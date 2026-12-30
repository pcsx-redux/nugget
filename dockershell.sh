#!/bin/sh

# The directory mounted as /project is the closest one that holds both this
# script and the current directory, so that a project can have this repository
# as a subdirectory. The whole file system is not mounted.
CWD=$(pwd)
ROOT=$(cd "$(dirname "$0")" && pwd)
while [ "$ROOT" != / ]; do
    case "$CWD/" in
        "$ROOT"/*) break ;;
    esac
    ROOT=$(dirname "$ROOT")
done
[ "$ROOT" = / ] && ROOT=$CWD

docker pull ghcr.io/grumpycoders/pcsx-redux-build:latest
docker run --rm -t -i -w"/project${CWD#"$ROOT"}" -v "${ROOT}:/project" -u `id -u`:`id -g` --device /dev/fuse --cap-add SYS_ADMIN --security-opt apparmor:unconfined ghcr.io/grumpycoders/pcsx-redux-build:latest bash -l
