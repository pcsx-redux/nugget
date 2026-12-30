#!/bin/bash
# Run protocol.py against the monitor in PCSX-Redux, over its SIO1 server:
#
#   run.sh <pcsx-redux or its AppRun> <openbios.bin> [monitor-retail.ps-exe] [protocol.py options]
#
# With a PS-EXE the monitor under test is the retail host's, on that OpenBIOS;
# without one it is the monitor built into the image (make MONITOR=1
# MONITOR_LINK=SIO1). CPU=-dynarec picks the other CPU core, PORT another port.
set -eu

emu=$1 bios=$2
shift 2
args=() load=()
case "${1:-}" in
*.ps-exe)
    load=(-loadexe "$1")
    args=(--loader "$1")
    shift
    ;;
esac
cpu=${CPU:--interpreter} port=${PORT:-16699}
# The dynarec has neither the cop0 debug unit nor address errors on loads.
[ "$cpu" = -interpreter ] || args+=(--dynarec)
if [ -z "${DISPLAY:-}" ]; then
    # Its own X server, gone with the emulator.
    x=(xvfb-run -a)
else
    x=()
fi

home=$(mktemp -d)
# SIO1 in raw mode, plain bytes both ways, and no pause on the faults that are
# the monitor's to report. -testmode would ignore this file.
cat > "$home/pcsx.json" << EOF
{"emulator": {"Debug": {"SIO1Server": true, "SIO1ServerPort": $port, "SIO1Mode": 1, "FirstChanceException": 0}}}
EOF
HOME=$home setsid "${x[@]}" "$emu" -no-ui -stdout -portable "$home" "$cpu" -bios "$bios" ${load[@]+"${load[@]}"} -run \
    > "$home/log" 2>&1 < /dev/null &
pid=$!
trap 'kill -- -$pid 2> /dev/null || true; wait $pid 2> /dev/null || true; rm -rf "$home"' EXIT

rc=0
python3 "$(dirname "$0")/protocol.py" --emulator "${args[@]}" "127.0.0.1:$port" "$@" || rc=$?
[ $rc -eq 0 ] || { echo "--- the emulator's last lines"; tail -20 "$home/log"; }
exit $rc
