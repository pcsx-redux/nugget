#!/bin/sh
# What the options of openbios/README.md select, read from the commands make
# would run. On a copy, since even make -n writes the stamps of common.mk.
cd "$(dirname "$0")/../../.." || exit 1
status=0

tmp=$(mktemp -d) || exit 1
trap 'rm -rf "$tmp"' EXIT
# The copy sits two directories down, as src/mips does in PCSX-Redux.
mkdir -p "$tmp/src/mips/psyqo" "$tmp/src/mips/openbios" "$tmp/src/mips/shell" "$tmp/src/mips/shello"
cp common.mk ./*.ld "$tmp/src/mips"
cp psyqo/psyqo.mk "$tmp/src/mips/psyqo"
for d in openbios shell shello; do cp $d/Makefile "$tmp/src/mips/$d"; done
cp openbios/*.ld "$tmp/src/mips/openbios"
cd "$tmp/src/mips" || exit 1
: > openbios/probe.c

fail() { echo "FAIL: $*"; status=1; }
# Without sources and without the other directories, only the last steps are left.
commands() { make -n -C "$@" SRCS= MAKE=true 2>&1; }

# The arcade boards have no cart port, no CD-ROM and no shell.
for board in system573 zn1 zn2; do
    for option in BOOT=cart BOOT_MODE=fast; do
        out=$(commands openbios openbios.elf probe.o BOARD=$board $option)
        echo "$out" | grep -q '/psx-bios\.ld' || fail "BOARD=$board $option is not linked as a ROM"
        echo "$out" | grep -q 'DOPENBIOS_BOOT_MODE_NO_CDROM' || fail "BOARD=$board $option boots from CD-ROM"
    done
done

# The packer: PCSX-Redux's own when there is one, else the one in PATH.
packer() { commands "$1" "$1.bin" PACK_SHELL=true $2 | sed -n 's/^\([^ ]*\) .* -tload .*/\1/p'; }
expect() { [ "$1" = "$2" ] || fail "$3: the packer is '$1', expected '$2'"; }
for shell in shell shello; do
    expect "$(packer $shell)" ps1-packer "$shell"
    expect "$(packer $shell PS1PACKER=/opt/pack)" /opt/pack "$shell with PS1PACKER"
    : > "$tmp/ps1-packer"
    expect "$(packer $shell)" ../../../ps1-packer "$shell in PCSX-Redux"
    mv "$tmp/ps1-packer" "$tmp/ps1-packer.exe"
    expect "$(packer $shell)" ../../../ps1-packer.exe "$shell in PCSX-Redux on Windows"
    rm "$tmp/ps1-packer.exe"
done

# The cart image has the kernel's RAM part packed too, the ROM has not.
packs_data() { commands openbios openbios.bin PACK_SHELL=true "$1" | grep -q 'ps1-packer openbios\.data\.elf .* -nokernel '; }
packs_data BOOT=cart || fail "BOOT=cart PACK_SHELL=true does not pack .data"
packs_data BOOT=rom && fail "BOOT=rom PACK_SHELL=true packs .data, and boot/psx.s is not built for it"

[ $status -eq 0 ] && echo "openbios-options: OK"
exit $status
