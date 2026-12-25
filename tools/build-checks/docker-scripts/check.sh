#!/bin/sh
# dockermake.sh and dockershell.sh, with a docker that only prints what it is
# asked: the current directory has to exist in the container, and hold what a
# Makefile there reaches in this repository.
cd "$(dirname "$0")/../../.." || exit 1
nugget=$(pwd)
status=0

tmp=$(mktemp -d) || exit 1
trap 'rm -rf "$tmp"' EXIT
tmp=$(cd "$tmp" && pwd)

mkdir "$tmp/bin"
cat > "$tmp/bin/docker" <<'EOF'
#!/bin/sh
[ "$1" = run ] || exit 0
for a in "$@"; do echo "[$a]"; done
EOF
chmod +x "$tmp/bin/docker"
PATH="$tmp/bin:$PATH"

# A project with this repository in third_party/nugget, its sibling whose name
# starts the same, and a directory to run from with a space in its name.
project="$tmp/my hello"
mkdir -p "$project/third_party/nugget/openbios" "$project/third_party/nugget2" "$project/src"
cp "$nugget"/dockermake.sh "$nugget"/dockershell.sh "$project/third_party/nugget"
cp "$nugget"/openbios/build.sh "$project/third_party/nugget/openbios"

# check <directory to run from> <script> <directory mounted> <directory in the container>
check() {
    out=$(cd "$1" && "$2")
    echo "$out" | grep -qxF "[$3:/project]" && echo "$out" | grep -qxF -e "[-w$4]" && return
    echo "FAIL: ${2##*/} in $1: expected $3 mounted and $4 entered, got"
    echo "$out"
    status=1
}

inner="$project/third_party/nugget"
for script in dockermake.sh dockershell.sh; do
    check "$inner" ./$script "$inner" /project
    check "$inner/openbios" ../$script "$inner" /project/openbios
    check "$project" third_party/nugget/$script "$project" /project
    check "$project/src" ../third_party/nugget/$script "$project" /project/src
    check "$inner/../nugget2" ../nugget/$script "$project/third_party" /project/nugget2
done
# From anywhere, on OpenBIOS.
check "$project" "$inner/openbios/build.sh" "$inner" /project/openbios

args=$(cd "$inner" && ./dockermake.sh "CPPFLAGS=-DA -DB" all | tail -n 3 | tr '\n' ' ')
[ "$args" = "[make] [CPPFLAGS=-DA -DB] [all] " ] || { echo "FAIL: dockermake.sh passes $args"; status=1; }

[ $status -eq 0 ] && echo "docker-scripts: OK"
exit $status
