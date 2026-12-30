#!/bin/sh
# What a program is linked with counts as much as what it is made of: a change
# of a link setting links it again, and no change does nothing. Also here, what
# the linker scripts and the output directory promise.
cd "$(dirname "$0")" || exit 1
PREFIX=${PREFIX:-mipsel-none-elf}
status=0

fail() { echo "FAIL: $*"; status=1; }
build() { make "$@" all > build.log 2>&1 || { fail "make $* does not build"; cat build.log; }; }
# These arguments were just built with.
settled() { build "$@"; grep -q 'Nothing to be done' build.log || { fail "make $* works again on an unchanged build"; cat build.log; }; }
symbol() { $PREFIX-nm "$1" | sed -n "s/ . $2\$//p"; }
cleanup() { rm -rf out own.ld *.log; make clean > /dev/null 2>&1; }

cleanup
build
settled
[ "$(head -c 3 linksettings.cpe)" = CPE ] || fail "TYPE=cpe is not a CPE"

build TYPE=ps-exe
settled TYPE=ps-exe
[ "$(head -c 8 linksettings.ps-exe)" = "PS-X EXE" ] || fail "TYPE=ps-exe after TYPE=cpe is not a PS-X EXE"

# Two programs from the same directory, one after the other.
build TARGET=one
build TARGET=two TYPE=ps-exe
settled TARGET=one
settled TARGET=two TYPE=ps-exe

# Any load address in RAM, in every format.
for type in cpe ps-exe; do
    for address in 80030000 80001000; do
        build TYPE=$type LDFLAGS_Release="-Os -Wl,--defsym=TLOAD_ADDR=0x$address"
        [ "$(symbol linksettings.elf _start)" = $address ] || fail "TYPE=$type is not linked at $address"
    done
done

# A source taken out of the list, whose object is already there.
build SRCS="main.c extra.c"
settled SRCS="main.c extra.c"
build
grep -q 'Nothing to be done' build.log && fail "a source removed stays in the program"

# Cleaning and building at once, on a built tree, keeps -j, the makefile and
# the variables.
rm -rf out
build -f Makefile TYPE=ps-exe BINDIR=out/
make -j8 -f Makefile TYPE=ps-exe BINDIR=out/ clean all > build.log 2>&1 || { fail "make -j8 clean all"; cat build.log; }
[ -f out/linksettings.ps-exe ] || { fail "make -j8 clean all leaves no output"; cat build.log; }
make TYPE=ps-exe BINDIR=out/ clean > /dev/null 2>&1

cp ../../../cpe.ld own.ld
build LDSCRIPT=own.ld
settled LDSCRIPT=own.ld
sed 's/^__dcache  .*/&\n__edited = 0x1234;/' ../../../cpe.ld > own.ld
build LDSCRIPT=own.ld
[ "$(symbol linksettings.elf __edited)" = 00001234 ] || fail "an edited linker script is not linked with"

# The startup code clears the bss a word at a time.
for script in cpe ps-exe xmake; do
    build LDSCRIPT=../../../$script.ld
    for s in __bss_start __bss_end; do
        case $(symbol linksettings.elf $s) in
            *[048c]) ;;
            *) fail "$script.ld: $s is not a multiple of 4" ;;
        esac
    done
done

# Data in sections no script names is loaded, and only what has no data in the
# file is cleared. The exe is whole sectors, as many as its header says.
for script in cpe ps-exe xmake; do
    build SRCS=sections.c LDSCRIPT=../../../$script.ld TYPE=ps-exe
    bss=$(symbol linksettings.elf __bss_start)
    end=$(symbol linksettings.elf __bss_end)
    for s in in_mydata in_mybss in_named; do
        [ $((0x$(symbol linksettings.elf $s))) -lt $((0x$bss)) ] || fail "$script.ld: $s is initialized, and in the bss"
    done
    nobits=$((0x$(symbol linksettings.elf in_nobits)))
    [ $nobits -ge $((0x$bss)) ] && [ $nobits -lt $((0x$end)) ] || fail "$script.ld: in_nobits has no data, and is not in the bss"
done
build SRCS=sections.c TYPE=ps-exe
size=$(od -An -tu4 -j28 -N4 linksettings.ps-exe)
[ $(wc -c < linksettings.ps-exe) -eq $((size + 2048)) ] || fail "the header says $size bytes, and the exe has $(wc -c < linksettings.ps-exe)"
[ $((size % 2048)) -eq 0 ] || fail "the exe is not whole sectors"

# What the program asks for the stack is there, or it does not link. The bss
# leaves a bit less than 96 KB.
for script in cpe ps-exe xmake; do
    link="SRCS=sections.c LDSCRIPT=../../../$script.ld DEFINES=BIG=0x1d8000"
    build $link LDFLAGS_Release="-Os -Wl,--defsym=__stack_reserve=0x10000"
    if make $link LDFLAGS_Release="-Os -Wl,--defsym=__stack_reserve=0x20000" all > build.log 2>&1; then
        fail "$script.ld: less is left than __stack_reserve, and it links"
    elif ! grep -q __stack_reserve build.log; then
        fail "$script.ld: the error does not name __stack_reserve"
        cat build.log
    fi
done

build TYPE=library BINDIR=out/
[ -f out/liblinksettings.a ] || fail "BINDIR has no library in it"
build
build LIBRARIES=out/liblinksettings.a
grep -q 'out/liblinksettings.a' build.log || fail "a library added is not linked with"
settled LIBRARIES=out/liblinksettings.a
build BINDIR=out/
settled BINDIR=out/

make BINDIR=out/ clean > /dev/null 2>&1
rmdir out || fail "make clean leaves files in BINDIR"
for args in TARGET=one "TARGET=two TYPE=ps-exe" TYPE=ps-exe TARGET=linksettings SRCS=extra.c SRCS=sections.c; do make $args clean > /dev/null 2>&1; done
rm -f own.ld *.log
left=$(ls | grep -vx -e Makefile -e main.c -e extra.c -e sections.c -e check.sh)
[ -z "$left" ] || fail "make clean leaves" $left

[ $status -eq 0 ] && echo "link-settings: OK"
exit $status
