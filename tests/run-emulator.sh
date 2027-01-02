#!/bin/bash
# Run the test suite's ps-exes in PCSX-Redux and grade each on a positive
# success line, never on the absence of a failure one.
#
#   tests/run-emulator.sh <path to pcsx-redux or its AppRun> [openbios.bin]
#   tests/run-emulator.sh --list     prints every ps-exe listed below
#
# Run from the repository root, after `make -C tests all PCSX_TESTS=true`.
# Every ps-exe under tests/ has to be listed below, either as a test or as
# a skip with its reason; one that is neither fails the run, so a new test
# cannot be left out of CI by accident. check-lists.sh checks that without
# building anything.

set -u

# SDL wants a display even under -testmode. One X server for the whole run:
# parallel `xvfb-run -a` instances race for the same display number, and the
# loser's emulator dies with exit 1 when the winner tears its server down.
if [ "${1:-}" != --list ] && [ -z "${DISPLAY:-}" ]; then
    exec xvfb-run -a "$0" "$@"
fi

EMU=${1:?usage: $0 <pcsx-redux> [openbios.bin]}
BIOS=${2:-openbios/openbios.bin}
JOBS=${JOBS:-$(nproc)}
TIMEOUT=${TIMEOUT:-60}
# A run with these leaves the test's XML report behind, and fails without it.
REPORT='-pcdrv -pcdrvbase @HOME@ -guestarg=--reporter -guestarg=xml -guestarg=--out -guestarg=report.xml'

CESTER='^Synthesis: SUCCESS Tests: [0-9]+ \| Passing: [1-9][0-9]* \| Failing: 0'

# name;ps-exe;cpu;success regex;extra flags[;timeout in seconds, default $TIMEOUT]
TESTS=(
    "kernel-lib;bios/kernel-lib/kernel-lib;interpreter dynarec;$CESTER;"
    "kernel-objects;bios/kernel-objects/kernel-objects;interpreter dynarec;$CESTER;"
    "kernel-printf-strcmp;bios/kernel-printf-strcmp/kernel-printf-strcmp;interpreter dynarec;$CESTER;"
    "kernel-conformance;bios/kernel-conformance/kernel-conformance;interpreter dynarec;$CESTER;"
    "kernel-heap;bios/kernel-heap/kernel-heap;interpreter dynarec;$CESTER;"
    "kernel-setconf;bios/kernel-setconf/kernel-setconf;interpreter dynarec;$CESTER;"
    "kernel-files;bios/kernel-files/kernel-files;interpreter dynarec;$CESTER;"
    "kernel-calls;bios/kernel-calls/kernel-calls;interpreter dynarec;$CESTER;"
    "kernel-exceptions;bios/kernel-exceptions/kernel-exceptions;interpreter dynarec;$CESTER;"
    "cd-conformance;bios/cd-conformance/cd-conformance;interpreter dynarec;$CESTER;-exec dofile('tests/bios/cd-conformance/make-disc.lua')('full');240"
    "cd-no-disc;cdrom/no-disc/cd-no-disc;interpreter dynarec;$CESTER;"
    "cd-conformance-no-disc;bios/cd-conformance/cd-conformance;interpreter dynarec;$CESTER;"
    "tty-circ;bios/tty-circ/tty-circ;interpreter dynarec;$CESTER;"
    "libc-conformance;bios/libc-conformance/libc-conformance;interpreter dynarec;$CESTER;"
    "cop0;cpu/cop0/cop0;interpreter;$CESTER;-debugger"
    "cop0-data-break;cpu/cop0-data-break/cop0-data-break;interpreter;$CESTER;-debugger"
    "cop-branch;cpu/cop-branch/cop-branch;interpreter dynarec;$CESTER;-debugger"
    "cpu;cpu/cpu/cpu;interpreter dynarec;$CESTER;"
    "crt0-cop2;cpu/crt0-cop2/crt0-cop2;interpreter dynarec;$CESTER;"
    "dma;dma/dma/dma;interpreter dynarec;$CESTER;-debugger"
    "dma-rewrite2;dma/rewrite2/dma-rewrite2;interpreter dynarec;$CESTER;"
    "dma-ram-edge;dma/ram-edge/dma-ram-edge;interpreter dynarec;$CESTER;"
    "dma-burst-registers;dma/burst-registers/burst-registers;interpreter dynarec;$CESTER;"
    "dma-edges;dma/edges/edges;interpreter dynarec;$CESTER;"
    "list-end-window;dma/list-end-window/list-end-window;interpreter dynarec;$CESTER;"
    "gpu-command;gpu/command/gpu-command;interpreter;$CESTER;"
    "gpu-dma-dreq;gpu/dma-dreq/gpu-dma-dreq;interpreter dynarec;$CESTER;"
    "gpu-dma-loop;gpu/dma-loop/gpu-dma-loop;interpreter dynarec;$CESTER;"
    "gpu-dma-node;gpu/dma-node/gpu-dma-node;interpreter;$CESTER;"
    "gpu-fifo-overflow;gpu/fifo-overflow/gpu-fifo-overflow;interpreter dynarec;$CESTER;"
    "gpu-split-commands;gpu/split-commands/gpu-split-commands;interpreter dynarec;$CESTER;"
    "gpu-nop-effects;gpu/nop-effects/gpu-nop-effects;interpreter dynarec;$CESTER;"
    "gpu-dma-forced;gpu/dma-forced/gpu-dma-forced;interpreter dynarec;$CESTER;"
    "dev-wide;bus/dev-wide/dev-wide;interpreter dynarec;$CESTER;"
    "ondie-write-width;bus/ondie-write-width/ondie-write-width;interpreter dynarec;$CESTER;"
    "device-size;bus/device-size/device-size;interpreter dynarec;$CESTER;"
    "istat-bits;cpu/istat-bits/istat-bits;interpreter dynarec;$CESTER;"
    "partial-writes;bus/partial-writes/partial-writes;interpreter dynarec;$CESTER;"
    "narrow-loads;bus/narrow-loads/narrow-loads;interpreter dynarec;$CESTER;"
    "store-load-order;bus/store-load-order/store-load-order;interpreter dynarec;$CESTER;"
    "fetch-store-order;bus/fetch-store-order/fetch-store-order;interpreter dynarec;$CESTER;"
    "write-order;bus/write-order/write-order;interpreter dynarec;$CESTER;"
    "gpu-fbrect;gpu/fbrect/gpu-fbrect;interpreter;$CESTER;"
    "gpu-irq;gpu/irq/gpu-irq;interpreter;$CESTER;"
    "gpu-polyline;gpu/polyline/gpu-polyline;interpreter;$CESTER;"
    "gpu-vram-move;gpu/vram-move/gpu-vram-move;interpreter;$CESTER;"
    "gpu-async-stress;gpu/async-stress/gpu-async-stress;interpreter;$CESTER;"
    "gpu-timing;gpu/timing/gpu-timing;interpreter dynarec;$CESTER;;120"
    "gpu-dfe-480i;gpu/dfe-480i/gpu-dfe-480i;interpreter dynarec;$CESTER;"
    "gpu-dfe-modes;gpu/dfe-modes/gpu-dfe-modes;interpreter dynarec;$CESTER;"
    "gpu-fill-width;gpu/fill-width/gpu-fill-width;interpreter dynarec;$CESTER;"
    "gpu-cache-flush;gpu/cache-flush/gpu-cache-flush;interpreter dynarec;$CESTER;"
    "gpu-texture-feedback;gpu/texture-feedback/gpu-texture-feedback;interpreter dynarec;$CESTER;"
    "gpu-cache-keys;gpu/cache-keys/gpu-cache-keys;interpreter dynarec;$CESTER;"
    "gpu-clut-load;gpu/clut-load/gpu-clut-load;interpreter dynarec;$CESTER;"
    "gpu-rect-flip;gpu/rect-flip/gpu-rect-flip;interpreter dynarec;$CESTER;"
    "gpu-texpage-open-bus;gpu/texpage-open-bus/gpu-texpage-open-bus;interpreter dynarec;$CESTER;"
    "gpu-dma-done;gpu/dma-done/gpu-dma-done;interpreter dynarec;$CESTER;"
    "gpu-dma-rates;gpu/dma-rates/gpu-dma-rates;interpreter dynarec;$CESTER;"
    "gpu-dma-huge-block;gpu/dma-huge-block/gpu-dma-huge-block;interpreter dynarec;$CESTER;"
    "gpu-attribute-order;gpu/attribute-order/gpu-attribute-order;interpreter dynarec;$CESTER;"
    "gpu-attribute-order-poly;gpu/attribute-order-poly/gpu-attribute-order-poly;interpreter dynarec;$CESTER;"
    "gpu-polyline-cost;gpu/polyline-cost/gpu-polyline-cost;interpreter dynarec;$CESTER;"
    "gpu-gpustat-mirror;gpu/gpustat-mirror/gpu-gpustat-mirror;interpreter dynarec;$CESTER;"
    "gpu-display-limits;gpu/display-limits/gpu-display-limits;interpreter dynarec;$CESTER;"
    "gpu-gp1-query;gpu/gp1-query/gpu-gp1-query;interpreter dynarec;$CESTER;"
    "gpu-gp1-details;gpu/gp1-details/gpu-gp1-details;interpreter dynarec;$CESTER;"
    "gpu-timing-modes;gpu/timing-modes/gpu-timing-modes;interpreter dynarec;$CESTER;;180"
    "gpu-subdivision;gpu/subdivision/gpu-subdivision;interpreter dynarec;$CESTER;;180"
    "gpu-port-width;gpu/port-width/gpu-port-width;interpreter dynarec;$CESTER;"
    "gpu-ready-bits;gpu/ready-bits/gpu-ready-bits;interpreter dynarec;$CESTER;"
    "gpu-color-depth;gpu/color-depth/gpu-color-depth;interpreter dynarec;$CESTER;"
    "gpustat-texpage-bits;gpu/gpustat-texpage-bits/gpustat-texpage-bits;interpreter dynarec;$CESTER;"
    "gpu-tpage-cull;gpu/tpage-cull/gpu-tpage-cull;interpreter dynarec;$CESTER;"
    "gpuread-latch;gpu/gpuread-latch/gpuread-latch;interpreter dynarec;$CESTER;"
    "gpustat-480i;gpu/gpustat-480i/gpustat-480i;interpreter dynarec;$CESTER;"
    "gpustat-timeline;gpu/gpustat-timeline/gpustat-timeline;interpreter dynarec;$CESTER;"
    "vblank-irq;gpu/vblank-irq/vblank-irq;interpreter dynarec;$CESTER;"
    "gpustat-cmd-ready;gpu/gpustat-cmd-ready/gpustat-cmd-ready;interpreter dynarec;$CESTER;"
    "shello-cards;bios/shello-cards/shello-cards;interpreter dynarec;^All tests passed!;"
    "shello-bootline;bios/shello-bootline/shello-bootline;interpreter dynarec;^All tests passed!;"
    "shello-cdcheck;bios/shello-cdcheck/shello-cdcheck;interpreter dynarec;^All disc checker checks passed;-exec dofile('tests/bios/shello-cdcheck/setup.lua');300"
    "shell-480i-wait;bios/shell-480i-wait/shell-480i-wait;interpreter dynarec;$CESTER;"
    "sio-reset;sio/reset/sio-reset;interpreter dynarec;^SIORST-PASS;"
    "sio1-misc;sio/sio1-misc/sio1-misc;interpreter dynarec;^SIO1MISC-PASS;"
    "sio0-txen-latch;sio/txen-latch/sio0-txen-latch;interpreter dynarec;$CESTER;"
    "setmem;bios/setmem/setmem;interpreter dynarec;$CESTER;"
    "cd-host-ports;cdrom/host-ports/cd-host-ports;interpreter dynarec;$CESTER;"
    "cd-command-overlap;cdrom/command-overlap/cd-command-overlap;interpreter dynarec;$CESTER;"
    "alloc-tracker;tooling/alloc-tracker/alloc-tracker;interpreter;^alloc-tracker: all [0-9]+ checks passed;-debugger"
    "get-random;tooling/get-random/get-random;interpreter dynarec;^get-random: PASS$;"
    "stack-bounds;tooling/stack-bounds/stack-bounds;interpreter;^stack-bounds: PASS;"
    "stack-bounds-churn;tooling/stack-bounds-churn/stack-bounds-churn;interpreter;^stack-bounds-churn: PASS;"
    "stack-bounds-heap-quiet;tooling/stack-bounds-heap-quiet/stack-bounds-heap-quiet;interpreter;^stack-bounds-heap-quiet: PASS;"
    "gte;gte/gte/gte;interpreter dynarec;$CESTER;"
    "gte-latency;gte/latency/gte-latency;interpreter dynarec;$CESTER;"
    "gte-latency-color;gte/latency-color/gte-latency-color;interpreter dynarec;$CESTER;"
    "gte-latency-dpc;gte/latency-dpc/gte-latency-dpc;interpreter dynarec;$CESTER;"
    "gte-latency-lzcs;gte/latency-lzcs/gte-latency-lzcs;interpreter dynarec;$CESTER;"
    "gte-latency-math;gte/latency-math/gte-latency-math;interpreter dynarec;$CESTER;"
    "gte-latency-misc;gte/latency-misc/gte-latency-misc;interpreter dynarec;$CESTER;"
    "gte-latency-mvmva;gte/latency-mvmva/gte-latency-mvmva;interpreter dynarec;$CESTER;"
    "gte-latency-perspective;gte/latency-perspective/gte-latency-perspective;interpreter dynarec;$CESTER;"
    "gte-latency-singles;gte/latency-singles/gte-latency-singles;interpreter dynarec;$CESTER;"
    "exception-state;cpu/exception-state/exception-state;interpreter;$CESTER;-debugger"
    "opcodes;cpu/opcodes/opcodes;interpreter dynarec;$CESTER;"
    "overwritten-code;cpu/overwritten-code/overwritten-code;interpreter;$CESTER;"
    "gte-gpl-overflow;gte/gpl-overflow/gte-gpl-overflow;interpreter dynarec;$CESTER;"
    "gte-unused-commands;gte/unused-commands/gte-unused-commands;interpreter dynarec;$CESTER;"
    "memctrl-map;bus/memctrl-map/memctrl-map;interpreter dynarec;$CESTER;"
    "gte-read-delay;gte/read-delay/gte-read-delay;interpreter dynarec;$CESTER;"
    "fetch-map;cpu/fetch-map/fetch-map;interpreter dynarec;$CESTER;"
    "gte-store-delay-branch;gte/store-delay-branch/gte-store-delay-branch;interpreter dynarec;$CESTER;"
    "gte-store-results;gte/store-results/gte-store-results;interpreter dynarec;$CESTER;"
    "icache;cpu/icache/icache;interpreter;$CESTER;"
    "isc-const;cpu/isc-const/isc-const;interpreter dynarec;$CESTER;"
    "load-delay;cpu/load-delay/load-delay;interpreter dynarec;$CESTER;"
    "store-ahead;cpu/store-ahead/store-ahead;interpreter;$CESTER;"
    "irq-branch-slot;cpu/irq-branch-slot/irq-branch-slot;interpreter dynarec;$CESTER;"
    "irq-loop;cpu/irq-loop/irq-loop;interpreter;$CESTER;"
    "libc;libc/libc/libc;interpreter dynarec;$CESTER;"
    "lwl-cases;cpu/lwl-cases/lwl-cases;interpreter dynarec;$CESTER;"
    "load-timings;bus/load-timings/load-timings;interpreter dynarec;$CESTER;"
    "load-costs;bus/load-costs/load-costs;interpreter;$CESTER;-bustiming"
    "loadexe;bios/loadexe/loadexe;interpreter dynarec;$CESTER;"
    "memcpy;libc/memcpy/memcpy;interpreter dynarec;$CESTER;"
    "libc-alloc;libc/alloc/libc-alloc;interpreter dynarec;$CESTER;"
    "lz4;libc/lz4/lz4;interpreter dynarec;$CESTER;"
    "modplayer-state;spu/modplayer-state/modplayer-state;interpreter dynarec;$CESTER;"
    "psmplayer-state;spu/psmplayer-state/psmplayer-state;interpreter dynarec;$CESTER;"
    "spdplayer-state;spu/spdplayer-state/spdplayer-state;interpreter dynarec;$CESTER;"
    "spu-upload-exact;spu/upload-exact/spu-upload-exact;interpreter dynarec;^SPU upload exact: PASS$;"
    "xmplayer-state;spu/xmplayer-state/xmplayer-state;interpreter dynarec;$CESTER;"
    "memops-unroll;libc/memops-unroll/memops-unroll;interpreter dynarec;$CESTER;"
    "itplayer-state;spu/itplayer-state/itplayer-state;interpreter dynarec;$CESTER;"
    "memcard;sio/memcard/memcard;interpreter;^memcard port 0: all [0-9]+ checks passed;;240"
    "memcard-bios;bios/memcard-bios/memcard-bios;interpreter;^memcard-bios port 0: all [0-9]+ checks passed;;120"
    "memcard-files;bios/memcard-files/memcard-files;interpreter;$CESTER;;120"
    "card-conformance;bios/card-conformance/card-conformance;interpreter dynarec;$CESTER;-exec PCSX.settings.emulator.Mcd2Inserted=false;240"
    "card-conformance-no-writes;bios/card-conformance-no-writes/card-conformance-no-writes;interpreter dynarec;$CESTER;-exec PCSX.settings.emulator.Mcd1Inserted=false;120"
    "card-write-error;bios/card-write-error/card-write-error;interpreter dynarec;$CESTER;-exec dofile('tests/bios/card-write-error/setup.lua');600"
    "pad-empty-port;bios/pad-empty-port/pad-empty-port;interpreter;$CESTER;-debugger -exec dofile('tests/bios/pad-empty-port/setup.lua')"
    "ack-wait;bios/ack-wait/ack-wait;interpreter dynarec;$CESTER;"
    "memcard-pad;sio/memcard-pad/memcard-pad;interpreter;^memcard-pad port 0: all [0-9]+ checks passed;;120"
    "memcard-eject;sio/memcard-eject/memcard-eject;interpreter dynarec;^memcard-eject: all [0-9]+ checks passed;-exec dofile('tests/sio/memcard-eject/setup.lua');240"
    "memset;libc/memset/memset;interpreter dynarec;$CESTER;"
    "pcdrv;tooling/pcdrv/pcdrv;interpreter dynarec;$CESTER;-pcdrv -pcdrvbase @HOME@"
    "pcdrv-net-off;tooling/pcdrv-net-off/pcdrv-net-off;interpreter dynarec;$CESTER;-pcdrv -pcdrvbase @HOME@"
    "pcdrv-probe-off;tooling/pcdrv-probe-off/pcdrv-probe-off;interpreter dynarec;$CESTER;-no-pcdrv"
    "psyqo;psyqo/lib/psyqo-tests;interpreter dynarec;^All tests passed!;$REPORT"
    "report-cester;tooling/pcdrv/pcdrv;interpreter dynarec;^</testsuite>;$REPORT"
    "cdda-waterfall-spectrum;psyqo/cdda-waterfall-spectrum/cdda-waterfall-spectrum;interpreter dynarec;^All tests passed!;"
    "psyqo-cdrom-status;psyqo/cdrom-status/cdrom-status;interpreter dynarec;^All CD-ROM status checks passed;-exec dofile('tests/psyqo/cdrom-status/setup.lua')"
    "psyqo-dmachain;psyqo/dmachain/dmachain;interpreter dynarec;^All 3 arms passed;"
    "psyqo-480i-clear;psyqo/480i-clear/clear480i;interpreter;^All 480i clear checks passed;"
    "psyqo-480i-flip;psyqo/480i-flip/flip480i;interpreter dynarec;^All 480i flip checks passed;"
    "psyqo-reinit;psyqo/reinit/reinit;interpreter dynarec;^All reinitialize checks passed;"
    "psyqo-vram-download;psyqo/vram-download/vram-download;interpreter dynarec;^All VRAM download checks passed;-pcdrv -pcdrvbase @HOME@"
    "psyqo-cdrom;psyqo/cdrom/cdrom;interpreter dynarec;^All CDRom checks passed;-exec dofile('tests/psyqo/cdrom/make-disc.lua');120"
    "psyqo-cdrom-cancel;psyqo/cdrom-cancel/cdrom-cancel;interpreter dynarec;^All CD-ROM cancel checks passed with a disc to read;-exec dofile('tests/psyqo/cdrom-cancel/setup.lua');300"
    "psyqo-cdrom-cancel-no-disc;psyqo/cdrom-cancel/cdrom-cancel;interpreter dynarec;^All CD-ROM cancel checks passed without a disc to read;;300"
    "str-player-alloc;cdrom/str-player-alloc/str-player-alloc;interpreter dynarec;^str-player-alloc: all checks passed;"
    "str-player;cdrom/str-player/str-player;interpreter dynarec;^str-player: all checks passed;-exec dofile('tests/cdrom/str-player/setup.lua');180"
    "archive;cdrom/archive/archive;interpreter dynarec;^archive: all checks passed;-exec dofile('tests/cdrom/archive/setup.lua')"
    "psyqo-takeover-break;psyqo/takeover-break/takeover-break;interpreter dynarec;^takeover-break: all checks passed;"
    "psyqo-spudma;psyqo/spudma/spudma;interpreter dynarec;^All SPU DMA checks passed;"
    "psyqo-lua;psyqo/lua/psyqo-lua-tests;interpreter dynarec;^All tests passed!;"
    "psyqo-spuinit;psyqo/spuinit/spuinit;interpreter dynarec;^All SPU initialize checks passed;"
    "psyqo-spukeys;psyqo/spukeys/spukeys;interpreter dynarec;^All SPU key-on checks passed;"
    "rumble;sio/rumble/rumble;interpreter dynarec;$CESTER;-exec dofile('tests/sio/rumble/setup.lua')"
    "pad-config;sio/pad-config/pad-config;interpreter dynarec;$CESTER;-exec dofile('tests/sio/rumble/setup.lua')"
    "pad-analog;sio/pad-analog/pad-analog;interpreter dynarec;^pad-analog: all [0-9]+ checks passed;-exec dofile('tests/sio/rumble/setup.lua')"
    "pad-analog-multitap;sio/pad-analog/pad-analog;interpreter dynarec;^pad-analog: all [0-9]+ checks passed;-exec dofile('tests/sio/pad-analog/setup-multitap.lua')"
    "card-commands;sio/card-commands/card-commands;interpreter dynarec;$CESTER;"
    "card-write;sio/card-write/card-write;interpreter dynarec;$CESTER;"
    "multitap-blocks;sio/multitap-blocks/multitap-blocks;interpreter dynarec;$CESTER;-exec dofile('tests/sio/multitap-blocks/setup.lua')"
    "spu-adpcm-decode;spu/adpcm-decode/spu-adpcm-decode;interpreter dynarec;$CESTER;"
    "spu-keyon-decode;spu/keyon-decode/spu-keyon-decode;interpreter dynarec;$CESTER;"
    "spu-pitch-mod;spu/pitch-mod/spu-pitch-mod;interpreter dynarec;$CESTER;"
    "spu-reverb-address;spu/reverb-address/spu-reverb-address;interpreter dynarec;$CESTER;"
    "spu-reverb-core;spu/reverb-core/spu-reverb-core;interpreter dynarec;$CESTER;"
    "spu-reverb-send;spu/reverb-send/spu-reverb-send;interpreter dynarec;$CESTER;"
    "spu-silent-pitch;spu/silent-pitch/spu-silent-pitch;interpreter dynarec;$CESTER;"
    "spu-mute;spu/mute/spu-mute;interpreter dynarec;$CESTER;"
    "spu-off;spu/spu-off/spu-off;interpreter dynarec;$CESTER;"
    "spu-irq-position;spu/irq-position/spu-irq-position;interpreter dynarec;$CESTER;"
    "spu-envx-write;spu/envx-write/spu-envx-write;interpreter dynarec;$CESTER;"
    "spu-key-timing;spu/key-timing/spu-key-timing;interpreter dynarec;$CESTER;"
    "spu-read-ahead;spu/read-ahead/spu-read-ahead;interpreter dynarec;$CESTER;"
    "spu-transfer;spu/transfer/spu-transfer;interpreter dynarec;$CESTER;"
    "spu-register-width;spu/register-width/spu-register-width;interpreter dynarec;$CESTER;"
    "spu-sweep-steps;spu/sweep-steps/spu-sweep-steps;interpreter dynarec;$CESTER;"
    "spu-pitch-write;spu/pitch-write/spu-pitch-write;interpreter dynarec;$CESTER;"
    "spu-voice-turns;spu/voice-turns/spu-voice-turns;interpreter dynarec;$CESTER;"
    "spu-mid-block;spu/mid-block/spu-mid-block;interpreter dynarec;$CESTER;"
    "spu-reverb-turns;spu/reverb-turns/spu-reverb-turns;interpreter dynarec;$CESTER;"
    "spu-volsweep;spu/volsweep/spu-volsweep;interpreter;^SPUVOLSWEEP: PASS \(0 failures\);"
    "spu-irqrefire;spu/irqrefire/spu-irqrefire;interpreter;^SPUIRQREFIRE: PASS \(0 failures\);"
    "spu-endx;spu/endx/spu-endx;interpreter dynarec;^SPUENDX: PASS;"
    "spu-endmute;spu/endmute/spu-endmute;interpreter dynarec;^SPUENDMUTE: PASS;"
    "spu-endredirect;spu/endredirect/spu-endredirect;interpreter dynarec;^SPUENDREDIRECT: PASS;"
    "spu-flag07;spu/flag07/spu-flag07;interpreter dynarec;^FLAG07: PASS \(0 failures\);"
    "spu-konlatch;spu/konlatch/spu-konlatch;interpreter dynarec;^SPUKONLATCH: PASS failures=0;"
    "spu-offvoice;spu/offvoice/spu-offvoice;interpreter dynarec;^SPUOFFVOICE: PASS;"
    "spu-revirq;spu/revirq/spu-revirq;interpreter dynarec;^REVIRQ: PASS \(0 failures\);"
    "cop0-write-keeps-registers;cpu/cop0-write-keeps-registers/cop0-write-keeps-registers;interpreter dynarec;$CESTER;"
    "io-map;cpu/io-map/io-map;interpreter;$CESTER;"
    "dcache;cpu/dcache/dcache;interpreter dynarec;$CESTER;"
    "mdec-status;mdec/status/mdec-status;interpreter dynarec;$CESTER;"
    "msan;tooling/msan/msan;interpreter dynarec;$CESTER;"
    "timers;timers/timers/timers;interpreter dynarec;$CESTER;"
    "timers-irq-modes;timers/irq-modes/timers-irq-modes;interpreter dynarec;$CESTER;"
    "sio1-ack;sio/sio1-ack/sio1-ack;interpreter dynarec;$CESTER;"
    "spu;spu/spu/spu;interpreter dynarec;$CESTER;;400"
    "gpu-raster-cull-disambiguation;gpu/raster/cull-disambiguation/gpu-raster-cull-disambiguation;interpreter;^=== phase23 complete === Checks: [0-9]+ \| Passing: [1-9][0-9]* \| Failing: 0;"
)
for s in edges-clipping line-endpoints-mask-bit edge-walker-stress texture-basic cross-primitive-mask \
         edge-walker-precision gouraud-color quad-flat texture-window-8-15 lines dither abr-matrix tex-rect \
         cull-thresholds tex-window-exhaustive uv-boundary affine stride-sweep stride-sign-cross row-walk-drift \
         uv-overflow slanted-gouraud dither-semi dither-classes tex-depth-3 semi-gate narrow-area; do
    TESTS+=("gpu-raster-$s;gpu/raster/$s/gpu-raster-$s;interpreter;$CESTER;")
done
# Booted from its disc by the kernel, see run_one. The disc's SYSTEM.CNF, and
# what the program has to find: EvCBs, TCBs, stack top, stack pointer, a0,
# the bits set in any of s1 to s7, arguments. The kernel's own stack pointer is
# not fixed, and after LoadExec s1 to s7 are the calling program's business.
while read -r variant events threads stack sp argc saved args; do
    TESTS+=("cd-boot-$variant;bios/cd-boot/cd-boot;interpreter dynarec;^cd-boot: events $events threads $threads \(safe\) stack $stack sp $sp a0 $argc a1 0 s1-s7 $saved header good args \[$args\]$;-fastboot -exec dofile('tests/bios/cd-conformance/make-disc.lua')('$variant')")
done <<'END'
full 12 5 801ffe00 801ffe00 1 0
none 10 4 801fff00 801fff00 1 0
args 12 5 801ffe00 801ffe00 1 0 one two
loadexec 12 5 801ffe00 801fff00 1 [0-9a-f]+ loadexec
event 12 4 00000000 801f[0-9a-f]{4} 1 0
tcb 10 5 00000000 801f[0-9a-f]{4} 1 0
boot 10 4 00000000 801f[0-9a-f]{4} 1 0
blank 10 4 00000000 801f[0-9a-f]{4} 1 0
junk 10 4 00000000 801f[0-9a-f]{4} 1 0
long 10 5 801ffe00 801ffe00 1 0
noequal 10 5 801ffe00 801ffe00 1 0
END
PROBE='^SUMMARY name=[^ ]+ passed=[1-9][0-9]* failed=0'
# These two exit 0 with one bank and with two, so each run also names the bank
# it has to find: an open gate reads open bus with 1MB and the second bank with
# 2MB, and clut-y-fold draws a fourth time only when the second bank is there.
BANK='^RESULT bank-probe summary lower_ok=1 gate0=mirror gate1='
FOLD='^SUMMARY name=clut-y-fold passed='
TESTS+=("2mb-vram-bank-probe-1mb;gpu/2mb-vram/bank-probe/bank-probe;interpreter;${BANK}open-bus$;")
TESTS+=("2mb-vram-bank-probe;gpu/2mb-vram/bank-probe/bank-probe;interpreter;${BANK}real$;-2mbvram")
TESTS+=("2mb-vram-clut-y-fold-1mb;gpu/2mb-vram/clut-y-fold/clut-y-fold;interpreter;${FOLD}3 failed=0;")
TESTS+=("2mb-vram-clut-y-fold;gpu/2mb-vram/clut-y-fold/clut-y-fold;interpreter;${FOLD}4 failed=0;-2mbvram")
for d in drawing-area-y drawing-offset-y gate-flip-queued primitives-cross texpage-upper transfer-h-quirk \
         transfer-wrap-y vram-blit-y vram-transfers-y; do
    TESTS+=("2mb-vram-$d;gpu/2mb-vram/$d/$d;interpreter;$PROBE;-2mbvram")
done

# ps-exe|reason
SKIPS=(
    "dma/rates/dma-rates|hardware timings, and MDEC pacing of DMA blocks, which the emulator does not model"
    "gpu/abort-drawing/gpu-abort-drawing|the emulator draws each primitive at once, so a reset has nothing to cut short"
    "dma/arbitration/dma-arbitration|the emulator runs each DMA to its end at once: no DPCR priorities"
    "mdec/bsdec/bsdec|hardware rig: needs a captured bs-in.bin staged beside it"
    "cpu/bcc-bits/bcc-bits|hardware probe: the emulator does not model bus timing, prints timings, no verdict"
    "cpu/bus-timing/bus-timing|hardware timings to within 4 cycles, which the emulator does not reproduce"
    "cdrom/cd-cmd-latency/cd-cmd-latency|probe: prints CD command timings, no verdict"
    "cpu/cop0-sr/cop0-sr|hardware probe: prints what each SR bit does, no verdict, and ends in the ROM through BEV"
    "cdrom/commands/cdrom-commands|needs the full-size disc from cdrom/common/create-test-iso.lua, run by the pcsx-redux gtests"
    "cdrom/reading/cdrom-reading|needs the full-size disc from cdrom/common/create-test-iso.lua, run by the pcsx-redux gtests"
    "cdrom/playback/cdrom-playback|needs the full-size disc from cdrom/common/create-test-iso.lua, run by the pcsx-redux gtests"
    "cdrom/race/cdrom-race|needs the full-size disc from cdrom/common/create-test-iso.lua, run by the pcsx-redux gtests"
    "cdrom/errors/cdrom-errors|needs the full-size disc from cdrom/common/create-test-iso.lua and Lua that moves the lid, run by the pcsx-redux gtests"
    "cdrom/cd-seek-time/cd-seek-time|hardware probe: needs the disc from cdrom/common/create-test-iso.lua, prints seek, read and pause timings, no verdict"
    "cdrom/cd-setmode-reading/cd-setmode-reading|hardware probe: needs the disc from cdrom/common/create-test-iso.lua, prints what arrives after a command during a read, no verdict"
    "cdrom/cd-pause-resume/cd-pause-resume|hardware probe: needs the disc from cdrom/common/create-test-iso.lua or a game disc, prints where a read goes on after a Pause, no verdict"
    "cdrom/cd-sector-overlap/cd-sector-overlap|hardware probe: needs the disc from cdrom/common/create-test-iso.lua or a game disc, prints which sector the data port gives when the next one arrives, no verdict"
    "cdrom/edc-probe/edc-probe|hardware probe: needs the disc from cdrom/common/create-test-iso.lua, prints what the drive does with bad EDC/ECC sectors, no verdict"
    "dma/modes/dma-modes|hardware probe: prints DMA register states per sync mode, loops forever, no verdict"
    "dma/priority/dma-priority|hardware probe: prints DMA arbitration timings, loops forever, no verdict"
    "spu/wide-writes/spu-wide-writes|hardware probe: prints SPU write miss counts, loops forever, no verdict"
    "gpu/dma-chain-polygons/dma-chain-polygons|probe: loops forever, no verdict"
    "gpu/nop/gpu-nop|probe: prints what each command changes"
    "gpu/fifo/gpu-fifo|hardware probe: prints FIFO readings, no verdict"
    "bus/fifo-depths/fifo-depths|hardware probe: prints FIFO depth readings, no verdict"
    "gte/math-bench/gte-math-bench|benchmark: prints timings, no verdict"
    "gte/latency-cached/gte-latency-cached|exits 1 in the emulator, whose commands take all their inputs at the start"
    "gte/write-to-use/gte-write-to-use|exits 2 in the emulator, which models a delay per command and register but not results mixing old and new terms; run by the pcsx-redux gtests"
    "gpu/dma-ring/gpu-dma-ring|emulator gap: a GPU linked list used as a ring needs GPU timing and back-pressure; Redux ends the loop at once (every assert is hardware-only)"
    "psyqo/report-fixture/report-fixture|fails on purpose: fixture for the psyqo snitch report, run by the pcsx-redux gtests"
    "psyqo/irq-cop2/irqcop2|takeover probe: psyqo owns the kernel, results over polled SIO1, spins at the end; run by hand on hardware"
    "psyqo/monitor/monitor-test|needs a host that speaks the monitor protocol on SIO1: run by tests/psyqo/monitor/check.py"
    "psyqo/irq-cost/irqcost|takeover probe: psyqo owns the kernel, prints VBlank interrupt costs over polled SIO1"
    "cpu/mult-timing/mult-timing|hardware probe: the emulator does not model multiply latency, prints timings, no verdict"
    "gte/timing/gte-timing|hardware probe: prints GTE command timings, no verdict"
    "pocketstation/memmap/pocketstation-memmap|needs a PocketStation in a card slot (every assert is hardware-only)"
    "spu/upload-tail/spu-upload-tail|hardware probe: prints per-arm tail loss across wait strategies, verdict only on its own controls"
    "spu/modplayer-upload-tail/modplayer-upload-tail|hardware probe: prints per-arm tail loss across wait strategies, verdict only on its own controls"
    "bus/mmio-partial-writes/mmio-partial-writes|probe: loops forever, no verdict"
    "bus/delay-size-autoinc/delay-size-autoinc|hardware probe: prints what Delay/Size bit 13 does to split accesses, no verdict"
    "cpu/bcc-narrow/bcc-narrow|hardware probe: prints BCC narrow-read results, no verdict"
    "cpu/bcc-store/bcc-store|hardware probe: prints where each BCC/IsC store goes, no verdict"
    "cpu/spad-isc/spad-isc|hardware probe: prints what scratchpad accesses do under each BCC/IsC, no verdict"
    "cpu/isc-bus/isc-bus|hardware probe: prints bus errors and i-cache hits for unmapped addresses under IsC, no verdict"
    "cpu/bus-boundary/bus-boundary|hardware probe: prints bus errors and values at memory-map edges and RAM_SIZE windows, no verdict"
    "bios/pad-timeout/pad-timeout|times the retail kernel's controller driver at places it finds by their instructions, which OpenBIOS does not have"
    "cdrom/decoder-regs/cd-decoder-regs|needs subfunction 71h of command 19h, which the emulator answers with an error"
    "bios/bootstate/bootstate|probe: prints the state a program is entered with, loops forever, no verdict"
    "bus/dev8-readback/dev8-readback|hardware probe: prints DEV8 Delay/Size readbacks, no verdict"
    "gte/store-delay/gte-store-delay|hardware probe: prints which value each GTE access sees, no verdict"
    "dma/chopping/dma-chopping|hardware probe: prints CPU progress during a chopped DMA2 transfer, no verdict"
    "dma/f8fc/dma-f8fc|hardware probe: prints 1F8010F8h/1F8010FCh around DMA transfers, no verdict"
    "bus/exp2-width/exp2-width|hardware probe: prints every access width to the EXP2 region, no verdict"
    "gpu/info8/gpu-info8|hardware probe: prints GP1(10h) index 08h readings, no verdict"
    "mdec/roundtrip/mdec-roundtrip|rig: needs a job file over pcdrv, writes the decoded output back, no verdict"
    "gpu/scanline-timing/scanline-timing|hardware probe: prints scanline and frame lengths, loops forever, no verdict"
    "spu/capring/spu-capring|hardware probe: prints capture ring readings, no verdict"
    "spu/envx/spu-envx|hardware probe: prints ENVX readings beside the expected values, always exits 0"
    "spu/revread/revread|hardware probe: graded on the digital audio tap, loops forever, no verdict"
    "spu/revstream/revstream|reverb stimulus for the digital audio tap: loops forever, no verdict"
    "tooling/msan-trip/msan-trip|expects exit 1, run by the pcsx-redux gtests"
    "tooling/stack-bounds-trip/stack-bounds-trip|expects exit 251, run by the pcsx-redux gtests"
    "tooling/stack-bounds-heap/stack-bounds-heap|expects exit 251, run by the pcsx-redux gtests"
    "tooling/profiler/profiler|fixture for the call-path profiler, checks nothing itself; run by the pcsx-redux gtests"
    "sio/sio1-rx/sio1-rx|needs a host that speaks the monitor protocol on SIO1"
    "bus/dev0-stores/dev0-stores|store-load-order with one more timing case, for a console with nothing in the expansion port"
    "sio/memcard-slot2/memcard-slot2|the memcard test built for slot 2: needs a memory card in slot 2"
    "bios/memcard-bios-slot2/memcard-bios-slot2|the memcard-bios test built for slot 2: needs a memory card in slot 2"
    "bios/memcard-files-slot2/memcard-files-slot2|the memcard-files test built for slot 2: needs a memory card in slot 2"
    "bios/format-no-card/format-no-card|needs slot 2 empty, and the emulator has a card in it"
    "bios/card-conformance-slot2/card-conformance-slot2|the card-conformance test built for slot 2: needs a memory card in slot 2"
    "bios/rom-speed/rom-speed|measures the console's ROM and waits for a DUART that is not there; the emulator does neither"
    "sio/card-commands-slot2/card-commands-slot2|the card-commands test built for slot 2: needs a memory card in slot 2"
    "sio/pad-config-port2/pad-config-port2|the pad-config test built for port 2: needs a DualShock 2 on port 2"
    "sio/ds2-buttons/ds2-buttons|needs a DualShock 2 on port 2"
    "sio/memcard-pad-slot2/memcard-pad-slot2|the memcard-pad test built for slot 2: needs a memory card in slot 2"
    "tooling/pcdrv-net/pcdrv-net|needs a TCP echo peer on 127.0.0.1:37373, which no CI job sets up"
    "tooling/report-scratchpad/report-scratchpad|checks nothing unless PCSX_TEST_REPORT_DIR is set, run by the pcsx-redux gtests with it set"
    "tooling/pcdrv-args/pcdrv-args|needs -guestarg arguments, run by the pcsx-redux gtests"
    "sio/multitap/multitap|needs -shmdisplay host input and multitap from pcsx-redux#2471, run by the pcsx-redux gtests"
    "sio/tapcard/tapcard|needs a setup-*.lua arm and tap memory cards in pcsx-redux, run by the pcsx-redux gtests"
)
for d in display-area-y fast-fill-h-quirk fast-fill-y gp1-09-matrix; do
    SKIPS+=("gpu/2mb-vram/$d/$d|probe for 2MB-VRAM hardware: loops forever, no verdict")
done

if [ "$EMU" = --list ]; then
    for t in "${TESTS[@]}"; do IFS=';' read -r _ exe _ <<< "$t"; echo "$exe"; done
    for s in "${SKIPS[@]}"; do echo "${s%%|*}"; done
    exit 0
fi

LOGS=$(mktemp -d)
fail=0

declare -A known
for t in "${TESTS[@]}"; do IFS=';' read -r _ exe _ <<< "$t"; known[$exe]=1; done
for s in "${SKIPS[@]}"; do known[${s%%|*}]=1; done
while read -r f; do
    f=${f#tests/}; f=${f%.ps-exe}
    if [ -z "${known[$f]:-}" ]; then
        echo "UNLISTED: tests/$f.ps-exe is neither run nor skipped in $0"
        fail=1
    fi
done < <(find tests -name '*.ps-exe' | sort)
for k in "${!known[@]}"; do
    if [ ! -f "tests/$k.ps-exe" ]; then
        echo "MISSING: tests/$k.ps-exe was not built"
        fail=1
    fi
done

BIOSFLAG=(-bios "$BIOS")

run_one() {
    local name=$1 exe=$2 cpu=$3 token=$4 extra=$5 limit=${6:-$TIMEOUT}
    local log="$LOGS/$name-$cpu.log"
    local t0=$SECONDS
    # A config dir each: concurrent first launches racing to create the
    # shared one, and its memory cards, hang some of them at boot.
    local home="$LOGS/home-$name-$cpu"
    mkdir -p "$home"
    extra=${extra//@HOME@/$home}
    # A test that skips the shell of the BIOS boots from the disc it made.
    local load=(-loadexe "tests/$exe.ps-exe")
    [[ $extra == *-fastboot* ]] && load=()
    # shellcheck disable=SC2086
    HOME="$home" XDG_CONFIG_HOME="$home/.config" timeout -k 10 "$limit" "$EMU" -no-ui -run -stdout -testmode "-$cpu" \
        "${BIOSFLAG[@]}" $extra ${load[@]+"${load[@]}"} > "$log" 2>&1
    local rc=$?
    local line
    line=$(sed 's/\x1b\[[0-9;]*m//g' "$log" | tr -d '\r' | grep -aE "$token" | tail -1)
    # Both kinds of report end by closing their root element.
    if [[ $extra == *--out* ]] && ! tail -c 40 "$home/report.xml" 2>/dev/null | grep -qE '</(testsuite|Catch2TestRun)>'; then
        line=
        echo "no complete report.xml" >> "$log"
    fi
    if [ $rc -eq 0 ] && [ -n "$line" ]; then
        echo "PASS $name ($cpu, $((SECONDS - t0))s): $line"
    else
        # One write, so parallel jobs cannot interleave into it.
        printf 'FAIL %s (%s, %ss): exit %s, no success line\n%s\n' "$name" "$cpu" \
            "$((SECONDS - t0))" "$rc" "$(sed 's/\x1b\[[0-9;]*m//g' "$log" | tail -40 | sed 's/^/    /')"
        return 1
    fi
}
export -f run_one
export EMU TIMEOUT LOGS
export BIOSFLAG_STR="${BIOSFLAG[*]}"

jobs=()
for t in "${TESTS[@]}"; do
    IFS=';' read -r name exe cpus token extra limit <<< "$t"
    for cpu in $cpus; do jobs+=("$name;$exe;$cpu;$token;$extra;$limit"); done
done

# Streamed as each run finishes, so a stuck run is visible while it is stuck.
printf '%s\n' "${jobs[@]}" | xargs -P "$JOBS" -d '\n' -I{} bash -c '
    IFS=";" read -r name exe cpu token extra limit <<< "$1"
    read -ra BIOSFLAG <<< "$BIOSFLAG_STR"
    run_one "$name" "$exe" "$cpu" "$token" "$extra" "$limit"
' _ {} | tee "$LOGS/results"

ran=${#jobs[@]}
passed=$(grep -c '^PASS ' "$LOGS/results")
echo
echo "=== SKIPPED (${#SKIPS[@]}) ==="
for s in "${SKIPS[@]}"; do echo "  tests/${s%%|*}.ps-exe: ${s#*|}"; done
echo
echo "=== $passed/$ran runs passed, ${#TESTS[@]} suites run, ${#SKIPS[@]} skipped, $(find tests -name '*.ps-exe' | wc -l) built ==="
[ "$passed" -eq "$ran" ] || fail=1
rm -rf "$LOGS"
exit $fail
