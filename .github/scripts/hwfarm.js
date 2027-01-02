'use strict';

// Runs the hardware test suite on the PS1 farm and grades it for the
// hwfarm/ps1 commit status. See .github/workflows/hwfarm.yml.
//
//   node .github/scripts/hwfarm.js run [--out results.json] [name...]
//   node .github/scripts/hwfarm.js list     prints every ps-exe listed below
//
// Run from the repository root, after `make -C tests all` (no PCSX_TESTS: the
// hardware runs every case, including the ones gated off for the emulator).
// HWTEST_TOKEN has to be set. With names, only those suites are submitted, and
// the exit code is 1 when they did not all pass. A name that is not in TESTS
// submits nothing and exits 2. Without names the verdict is in the results file.
//
// The farm is a post-merge lane, never a gate. All six consoles share one
// runner, and on its incident paths (heartbeat_timeout, lease_timeout,
// runner_lost) the coordinator synthesizes the result envelope, console
// revision included, from the request. A sick farm and a regression must not
// read the same, so every infrastructure outcome grades as "error", and
// "failure" is reserved for a verdict the test program itself produced.

const { execFileSync } = require('node:child_process');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

const CLI = ['-y', '@consoledev/hwtest@0.1.0'];
// One console of each: #3, #4 and #5. Any of them may get a test, so it has to
// pass on all three, unless its feature names the console. The PAL unit (#6) is
// left out because it is flaky.
const REVISIONS = ['SCPH-5501', 'SCPH-7501', 'SCPH-7001'];
const RUN_SECONDS = 300;
const TOTAL_SECONDS = 3600;
const POLL_MS = Number(process.env.HWFARM_POLL_MS || 10000);
// A submit that the farm's server or the way to it lost is sent again, under
// the same idempotency key. After this many tests in a row without a ticket
// the farm is down, and the rest is not tried.
const SUBMIT_ATTEMPTS = 3;
const GIVE_UP_AFTER = 5;
// The workflow stops the job after 120 minutes, and what is not written by then
// is lost. A lost submit takes two minutes, so submitting has a limit of its own.
const SUBMIT_MS = Number(process.env.HWFARM_SUBMIT_MS || 50 * 60 * 1000);
const RUN_MS = Number(process.env.HWFARM_RUN_MS || 105 * 60 * 1000);

// name;ps-exe under tests/[;feature]. Each one ends on the exit break from
// tests/runtime/runtime.c, which the farm reads back as the verdict. A feature
// restricts the test to the consoles advertising it, through its own job file.
const TESTS = [
    'kernel-objects;bios/kernel-objects/kernel-objects',
    'kernel-printf-strcmp;bios/kernel-printf-strcmp/kernel-printf-strcmp',
    'kernel-conformance;bios/kernel-conformance/kernel-conformance',
    'kernel-heap;bios/kernel-heap/kernel-heap',
    'kernel-setconf;bios/kernel-setconf/kernel-setconf',
    'kernel-files;bios/kernel-files/kernel-files',
    'kernel-calls;bios/kernel-calls/kernel-calls',
    'kernel-exceptions;bios/kernel-exceptions/kernel-exceptions',
    'cd-conformance;bios/cd-conformance/cd-conformance',
    'tty-circ;bios/tty-circ/tty-circ',
    'libc-conformance;bios/libc-conformance/libc-conformance',
    'kernel-lib;bios/kernel-lib/kernel-lib',
    'rom-speed;bios/rom-speed/rom-speed',
    'cop0;cpu/cop0/cop0',
    'cpu;cpu/cpu/cpu',
    'crt0-cop2;cpu/crt0-cop2/crt0-cop2',
    'exception-state;cpu/exception-state/exception-state',
    'opcodes;cpu/opcodes/opcodes',
    'overwritten-code;cpu/overwritten-code/overwritten-code',
    'gte-gpl-overflow;gte/gpl-overflow/gte-gpl-overflow',
    'gte-unused-commands;gte/unused-commands/gte-unused-commands',
    'memctrl-map;bus/memctrl-map/memctrl-map',
    'dma;dma/dma/dma',
    'dma-rewrite2;dma/rewrite2/dma-rewrite2',
    'dma-ram-edge;dma/ram-edge/dma-ram-edge',
    'dma-burst-registers;dma/burst-registers/burst-registers',
    'dma-edges;dma/edges/edges',
    'dma-rates;dma/rates/dma-rates',
    'dma-arbitration;dma/arbitration/dma-arbitration',
    'gpu-command;gpu/command/gpu-command',
    'gpu-async-stress;gpu/async-stress/gpu-async-stress',
    'gpu-abort-drawing;gpu/abort-drawing/gpu-abort-drawing',
    'gpu-dfe-480i;gpu/dfe-480i/gpu-dfe-480i',
    'gpu-dfe-modes;gpu/dfe-modes/gpu-dfe-modes',
    'gpu-fill-width;gpu/fill-width/gpu-fill-width',
    'gpu-cache-flush;gpu/cache-flush/gpu-cache-flush',
    'gpu-texture-feedback;gpu/texture-feedback/gpu-texture-feedback',
    'gpu-cache-keys;gpu/cache-keys/gpu-cache-keys',
    'gpu-clut-load;gpu/clut-load/gpu-clut-load',
    'gpu-rect-flip;gpu/rect-flip/gpu-rect-flip',
    'gpu-texpage-open-bus;gpu/texpage-open-bus/gpu-texpage-open-bus',
    'gpu-dma-done;gpu/dma-done/gpu-dma-done',
    'gpu-dma-rates;gpu/dma-rates/gpu-dma-rates',
    'gpu-dma-huge-block;gpu/dma-huge-block/gpu-dma-huge-block',
    'gpu-attribute-order;gpu/attribute-order/gpu-attribute-order',
    'gpu-attribute-order-poly;gpu/attribute-order-poly/gpu-attribute-order-poly',
    'gpu-polyline-cost;gpu/polyline-cost/gpu-polyline-cost',
    'gpu-gpustat-mirror;gpu/gpustat-mirror/gpu-gpustat-mirror',
    'gpu-display-limits;gpu/display-limits/gpu-display-limits',
    'gpu-gp1-query;gpu/gp1-query/gpu-gp1-query',
    'gpu-gp1-details;gpu/gp1-details/gpu-gp1-details',
    'gpu-timing-modes;gpu/timing-modes/gpu-timing-modes',
    'gpu-subdivision;gpu/subdivision/gpu-subdivision',
    'gpu-port-width;gpu/port-width/gpu-port-width',
    'gpu-ready-bits;gpu/ready-bits/gpu-ready-bits',
    'gpu-color-depth;gpu/color-depth/gpu-color-depth',
    'gpu-dma-dreq;gpu/dma-dreq/gpu-dma-dreq',
    'gpu-dma-loop;gpu/dma-loop/gpu-dma-loop',
    'gpu-dma-ring;gpu/dma-ring/gpu-dma-ring',
    'gpu-dma-node;gpu/dma-node/gpu-dma-node',
    'gpu-fifo-overflow;gpu/fifo-overflow/gpu-fifo-overflow',
    'gpu-split-commands;gpu/split-commands/gpu-split-commands',
    'gpu-nop-effects;gpu/nop-effects/gpu-nop-effects',
    'gpu-dma-forced;gpu/dma-forced/gpu-dma-forced',
    'gpuread-latch;gpu/gpuread-latch/gpuread-latch',
    'dev-wide;bus/dev-wide/dev-wide',
    'ondie-write-width;bus/ondie-write-width/ondie-write-width',
    'device-size;bus/device-size/device-size',
    'istat-bits;cpu/istat-bits/istat-bits',
    'partial-writes;bus/partial-writes/partial-writes',
    'narrow-loads;bus/narrow-loads/narrow-loads',
    'store-load-order;bus/store-load-order/store-load-order',
    'fetch-store-order;bus/fetch-store-order/fetch-store-order',
    'cop0-data-break;cpu/cop0-data-break/cop0-data-break',
    'list-end-window;dma/list-end-window/list-end-window',
    'gpu-timing;gpu/timing/gpu-timing',
    'gpu-fbrect;gpu/fbrect/gpu-fbrect',
    'gpu-irq;gpu/irq/gpu-irq',
    'gpu-polyline;gpu/polyline/gpu-polyline',
    'gpustat-480i;gpu/gpustat-480i/gpustat-480i',
    'gpustat-timeline;gpu/gpustat-timeline/gpustat-timeline',
    'vblank-irq;gpu/vblank-irq/vblank-irq',
    'gpustat-texpage-bits;gpu/gpustat-texpage-bits/gpustat-texpage-bits',
    'gpu-tpage-cull;gpu/tpage-cull/gpu-tpage-cull',
    'gpustat-cmd-ready;gpu/gpustat-cmd-ready/gpustat-cmd-ready',
    'gpu-vram-move;gpu/vram-move/gpu-vram-move',
    'gte;gte/gte/gte',
    'gte-latency;gte/latency/gte-latency',
    'gte-latency-cached;gte/latency-cached/gte-latency-cached',
    'gte-latency-color;gte/latency-color/gte-latency-color',
    'gte-latency-dpc;gte/latency-dpc/gte-latency-dpc',
    'gte-latency-lzcs;gte/latency-lzcs/gte-latency-lzcs',
    'gte-latency-math;gte/latency-math/gte-latency-math',
    'gte-latency-misc;gte/latency-misc/gte-latency-misc',
    'gte-latency-mvmva;gte/latency-mvmva/gte-latency-mvmva',
    'gte-latency-perspective;gte/latency-perspective/gte-latency-perspective',
    'gte-latency-singles;gte/latency-singles/gte-latency-singles',
    'gte-read-delay;gte/read-delay/gte-read-delay',
    'gte-store-delay-branch;gte/store-delay-branch/gte-store-delay-branch',
    'gte-store-results;gte/store-results/gte-store-results',
    'gte-write-to-use;gte/write-to-use/gte-write-to-use',
    'fetch-map;cpu/fetch-map/fetch-map',
    'icache;cpu/icache/icache',
    'io-map;cpu/io-map/io-map',
    'irq-branch-slot;cpu/irq-branch-slot/irq-branch-slot',
    'irq-loop;cpu/irq-loop/irq-loop',
    'isc-const;cpu/isc-const/isc-const',
    'load-delay;cpu/load-delay/load-delay',
    'store-ahead;cpu/store-ahead/store-ahead',
    'libc;libc/libc/libc',
    'libc-alloc;libc/alloc/libc-alloc',
    'lwl-cases;cpu/lwl-cases/lwl-cases',
    'load-timings;bus/load-timings/load-timings',
    'bus-timing;cpu/bus-timing/bus-timing',
    'lz4;libc/lz4/lz4',
    'mdec-status;mdec/status/mdec-status',
    'memcpy;libc/memcpy/memcpy',
    'memops-unroll;libc/memops-unroll/memops-unroll',
    'memset;libc/memset/memset',
    'modplayer-state;spu/modplayer-state/modplayer-state',
    'psmplayer-state;spu/psmplayer-state/psmplayer-state',
    'spdplayer-state;spu/spdplayer-state/spdplayer-state',
    'spu-upload-exact;spu/upload-exact/spu-upload-exact',
    'write-order;bus/write-order/write-order',
    'xmplayer-state;spu/xmplayer-state/xmplayer-state',
    'itplayer-state;spu/itplayer-state/itplayer-state',
    // A job with no assets gets no PCDRV host.
    'pcdrv-probe-off;tooling/pcdrv-probe-off/pcdrv-probe-off',
    'psyqo;psyqo/lib/psyqo-tests',
    'psyqo-480i-clear;psyqo/480i-clear/clear480i',
    'psyqo-480i-flip;psyqo/480i-flip/flip480i',
    'psyqo-cdda-spectrum;psyqo/cdda-waterfall-spectrum/cdda-waterfall-spectrum',
    'psyqo-cdrom-cancel;psyqo/cdrom-cancel/cdrom-cancel',
    'psyqo-dmachain;psyqo/dmachain/dmachain',
    'psyqo-lua;psyqo/lua/psyqo-lua-tests',
    'psyqo-reinit;psyqo/reinit/reinit',
    'psyqo-spudma;psyqo/spudma/spudma',
    'psyqo-spuinit;psyqo/spuinit/spuinit',
    'psyqo-spukeys;psyqo/spukeys/spukeys',
    // Checks the transfers only: the pictures need a PCDRV host.
    'psyqo-vram-download;psyqo/vram-download/vram-download',
    'spu;spu/spu/spu',
    'spu-adpcm-decode;spu/adpcm-decode/spu-adpcm-decode',
    'spu-endmute;spu/endmute/spu-endmute',
    'spu-endredirect;spu/endredirect/spu-endredirect',
    'spu-endx;spu/endx/spu-endx',
    'spu-envx-write;spu/envx-write/spu-envx-write',
    'spu-flag07;spu/flag07/spu-flag07',
    'spu-irq-position;spu/irq-position/spu-irq-position',
    'spu-irqrefire;spu/irqrefire/spu-irqrefire',
    'spu-key-timing;spu/key-timing/spu-key-timing',
    'spu-keyon-decode;spu/keyon-decode/spu-keyon-decode',
    'spu-konlatch;spu/konlatch/spu-konlatch',
    'spu-mute;spu/mute/spu-mute',
    'spu-off;spu/spu-off/spu-off',
    'spu-offvoice;spu/offvoice/spu-offvoice',
    'spu-pitch-mod;spu/pitch-mod/spu-pitch-mod',
    'spu-read-ahead;spu/read-ahead/spu-read-ahead',
    'spu-register-width;spu/register-width/spu-register-width',
    'spu-sweep-steps;spu/sweep-steps/spu-sweep-steps',
    'spu-reverb-address;spu/reverb-address/spu-reverb-address',
    'spu-reverb-core;spu/reverb-core/spu-reverb-core',
    'spu-reverb-send;spu/reverb-send/spu-reverb-send',
    'spu-silent-pitch;spu/silent-pitch/spu-silent-pitch',
    'spu-transfer;spu/transfer/spu-transfer',
    'spu-pitch-write;spu/pitch-write/spu-pitch-write',
    'spu-voice-turns;spu/voice-turns/spu-voice-turns',
    'spu-mid-block;spu/mid-block/spu-mid-block',
    'spu-reverb-turns;spu/reverb-turns/spu-reverb-turns',
    'spu-revirq;spu/revirq/spu-revirq',
    'spu-volsweep;spu/volsweep/spu-volsweep',
    'shello-cards;bios/shello-cards/shello-cards',
    'shello-bootline;bios/shello-bootline/shello-bootline',
    'shell-480i-wait;bios/shell-480i-wait/shell-480i-wait',
    'sio-reset;sio/reset/sio-reset',
    'sio1-misc;sio/sio1-misc/sio1-misc',
    'sio0-txen-latch;sio/txen-latch/sio0-txen-latch',
    'setmem;bios/setmem/setmem',
    'pad-timeout;bios/pad-timeout/pad-timeout',
    'ack-wait;bios/ack-wait/ack-wait',
    'cd-host-ports;cdrom/host-ports/cd-host-ports',
    'cd-command-overlap;cdrom/command-overlap/cd-command-overlap',
    'cd-no-disc;cdrom/no-disc/cd-no-disc',
    'cd-decoder-regs;cdrom/decoder-regs/cd-decoder-regs',
    'cop0-write-keeps-registers;cpu/cop0-write-keeps-registers/cop0-write-keeps-registers',
    'str-player-alloc;cdrom/str-player-alloc/str-player-alloc',
    'timers;timers/timers/timers',
    'timers-irq-modes;timers/irq-modes/timers-irq-modes',
    'sio1-ack;sio/sio1-ack/sio1-ack',
    // The farm runner answers its PCinit request, which is where the bytes come from.
    'sio1-rx;sio/sio1-rx/sio1-rx',
    // Each card test writes to the card in one fixed slot, and most erase it, so
    // it only runs on a console whose card in that slot is a test card. Another console's slot 1
    // holds a PocketStation.
    'memcard;sio/memcard/memcard;memcard-slot1',
    'memcard-slot2;sio/memcard-slot2/memcard-slot2;memcard-slot2',
    'memcard-bios;bios/memcard-bios/memcard-bios;memcard-slot1',
    'memcard-bios-slot2;bios/memcard-bios-slot2/memcard-bios-slot2;memcard-slot2',
    'memcard-files-slot2;bios/memcard-files-slot2/memcard-files-slot2;memcard-slot2',
    // The other slot has to be empty.
    'card-conformance;bios/card-conformance/card-conformance;memcard-slot1',
    'card-conformance-slot2;bios/card-conformance-slot2/card-conformance-slot2;memcard-slot2',
    // It needs slot 2 empty, and fails without calling format when something
    // answers there. The feature keeps it off the consoles with a card in slot 2.
    'format-no-card;bios/format-no-card/format-no-card;memcard-slot1',
    'memcard-pad;sio/memcard-pad/memcard-pad;memcard-slot1',
    'memcard-pad-slot2;sio/memcard-pad-slot2/memcard-pad-slot2;memcard-slot2',
    // Writes one unused sector of the test card in slot 2 and puts it back.
    'card-write;sio/card-write/card-write;memcard-slot2',
    // These only read, so the PocketStation is one of the cards.
    'card-commands;sio/card-commands/card-commands;memcard-slot1',
    'card-commands-pocketstation;sio/card-commands/card-commands;pocketstation-mc1',
    'card-commands-slot2;sio/card-commands-slot2/card-commands-slot2;memcard-slot2',
    // By controller: an SCPH-110, a DualShock 2, and a multitap.
    'rumble;sio/rumble/rumble;pad1-scph110',
    'pad-config;sio/pad-config/pad-config;pad1-scph110',
    'pad-analog;sio/pad-analog/pad-analog;pad1-scph110',
    'pad-config-port2;sio/pad-config-port2/pad-config-port2;pad2-ds2',
    'ds2-buttons;sio/ds2-buttons/ds2-buttons;pad2-ds2',
    'multitap-blocks;sio/multitap-blocks/multitap-blocks;tap1-memcard-b',
];
for (const s of ['edges-clipping', 'line-endpoints-mask-bit', 'edge-walker-stress', 'texture-basic', 'cross-primitive-mask',
                 'edge-walker-precision', 'gouraud-color', 'quad-flat', 'texture-window-8-15', 'lines', 'dither', 'abr-matrix',
                 'tex-rect', 'cull-thresholds', 'tex-window-exhaustive', 'uv-boundary', 'affine', 'stride-sweep',
                 'stride-sign-cross', 'row-walk-drift', 'uv-overflow', 'slanted-gouraud', 'cull-disambiguation',
                 'dither-semi', 'dither-classes', 'tex-depth-3', 'semi-gate', 'narrow-area'])
    TESTS.push(`gpu-raster-${s};gpu/raster/${s}/gpu-raster-${s}`);

// ps-exe|reason. As in run-emulator.sh, a ps-exe in neither list fails the
// run, so a new test cannot be left out by accident.
const SKIPS = [
    'bios/memcard-files/memcard-files|writes to the card in slot 1; the farm runs the slot 2 build',
    'bios/card-conformance-no-writes/card-conformance-no-writes|for a console whose slots are not known; card-conformance has the same cases and more',
    'bios/pad-empty-port/pad-empty-port|the emulator logs the accesses to SIO0, so it only runs there',
    'bios/card-write-error/card-write-error|a save state makes the card report the write error, so it only runs in the emulator',
    'mdec/bsdec/bsdec|needs a captured bs-in.bin staged beside it',
    'cpu/bcc-bits/bcc-bits|probe: prints timings, no verdict',
    'cdrom/cd-cmd-latency/cd-cmd-latency|probe: prints timings, no verdict',
    'cdrom/cd-seek-time/cd-seek-time|probe: needs the disc from cdrom/common/create-test-iso.lua, prints timings, no verdict',
    'cdrom/cd-setmode-reading/cd-setmode-reading|probe: needs the disc from cdrom/common/create-test-iso.lua, prints what arrives after a command during a read, no verdict',
    'cdrom/cd-pause-resume/cd-pause-resume|probe: needs the disc from cdrom/common/create-test-iso.lua or a game disc, prints where a read goes on after a Pause, no verdict',
    'cdrom/cd-sector-overlap/cd-sector-overlap|probe: needs the disc from cdrom/common/create-test-iso.lua or a game disc, prints which sector the data port gives when the next one arrives, no verdict',
    'cdrom/edc-probe/edc-probe|probe: needs the bad-sector disc, prints what the drive does, no verdict',
    'psyqo/cdrom/cdrom|needs its own disc',
    'bios/shello-cdcheck/shello-cdcheck|needs its own disc',
    'cdrom/str-player/str-player|needs its own disc',
    'cdrom/archive/archive|needs its own disc',
    'bios/cd-boot/cd-boot|needs to be booted from its own discs',
    'cdrom/commands/cdrom-commands|needs the disc from cdrom/common/create-test-iso.lua',
    'cdrom/reading/cdrom-reading|needs the disc from cdrom/common/create-test-iso.lua',
    'cdrom/playback/cdrom-playback|needs the disc from cdrom/common/create-test-iso.lua',
    'cdrom/race/cdrom-race|needs the disc from cdrom/common/create-test-iso.lua',
    'cdrom/errors/cdrom-errors|needs the disc from cdrom/common/create-test-iso.lua',
    'cpu/cop-branch/cop-branch|no hardware baseline recorded yet',
    'cpu/cop0-sr/cop0-sr|probe: prints what each SR bit does, no verdict, ends in the ROM through BEV',
    'cpu/dcache/dcache|no hardware baseline recorded yet',
    'psyqo/irq-cop2/irqcop2|takeover probe: psyqo owns the kernel, so no exit break; prints its verdict over SIO1 and spins',
    'psyqo/takeover-break/takeover-break|psyqo owns the kernel, so no exit break; prints its verdict over SIO1 and spins',
    'psyqo/monitor/monitor-test|needs a pcdrv host directory',
    'psyqo/irq-cost/irqcost|takeover probe: prints VBlank interrupt costs over SIO1, no verdict',
    'dma/modes/dma-modes|probe: loops forever, no verdict',
    'dma/priority/dma-priority|probe: loops forever, no verdict',
    'spu/wide-writes/spu-wide-writes|probe: loops forever, no verdict',
    'spu/upload-tail/spu-upload-tail|probe: prints per-arm tail loss across wait strategies, verdict only on its own controls',
    'spu/modplayer-upload-tail/modplayer-upload-tail|probe: prints per-arm tail loss across wait strategies, verdict only on its own controls',
    'gpu/dma-chain-polygons/dma-chain-polygons|probe: loops forever, no verdict',
    'gpu/nop/gpu-nop|probe: prints what each command changes',
    'gpu/fifo/gpu-fifo|probe: prints FIFO readings, no verdict',
    'bus/fifo-depths/fifo-depths|probe: prints FIFO depth readings, no verdict',
    'gte/math-bench/gte-math-bench|benchmark: prints timings, no verdict',
    'cpu/mult-timing/mult-timing|probe: prints timings, no verdict',
    'gte/timing/gte-timing|probe: prints timings, no verdict',
    'pocketstation/memmap/pocketstation-memmap|needs the PocketStation console, which the pin excludes',
    'bus/mmio-partial-writes/mmio-partial-writes|probe: loops forever, no verdict',
    'tooling/msan/msan|exercises the emulator memory sanitizer',
    'sio/multitap/multitap|needs a setup-*.lua writing the shared display block, so it only runs in the emulator',
    'sio/tapcard/tapcard|needs a setup-*.lua arm and tap memory cards in pcsx-redux, so it only runs in the emulator',
    'sio/memcard-eject/memcard-eject|needs the emulator Lua memory-card API to pull the card mid-transfer, so it only runs in the emulator',
    'tooling/msan-trip/msan-trip|exercises the emulator memory sanitizer',
    'tooling/alloc-tracker/alloc-tracker|exercises the emulator allocation tracker, needs -debugger',
    'bios/loadexe/loadexe|covers the emulator -loadexe path on the dynarec (pcsx-redux#2443), nothing to measure on silicon',
    'tooling/pcdrv/pcdrv|needs a pcdrv host directory',
    'tooling/pcdrv-net/pcdrv-net|needs a pcdrv host and a TCP echo peer',
    'tooling/pcdrv-net-off/pcdrv-net-off|needs a pcdrv host, checks the emulator with -pcdrvnet off',
    'tooling/pcdrv-args/pcdrv-args|needs a pcdrv host serving args://',
    'psyqo/report-fixture/report-fixture|fails on purpose: fixture for the psyqo report, checked by the pcsx-redux gtests',
    'bus/load-costs/load-costs|the same as load-timings on a console',
    'bus/dev0-stores/dev0-stores|stores to the expansion port, so it needs a console with nothing in it, and the pinned ones have a cartridge',
    'bus/delay-size-autoinc/delay-size-autoinc|probe: prints what Delay/Size bit 13 does to split accesses, no verdict',
    'cpu/bcc-narrow/bcc-narrow|probe: prints BCC narrow-read results, no verdict',
    'cpu/bcc-store/bcc-store|probe: prints where each BCC/IsC store goes, no verdict',
    'cpu/spad-isc/spad-isc|probe: prints what scratchpad accesses do under each BCC/IsC, no verdict',
    'cpu/isc-bus/isc-bus|probe: prints bus errors and i-cache hits for unmapped addresses under IsC, no verdict',
    'cpu/bus-boundary/bus-boundary|probe: prints bus errors and values at memory-map edges and RAM_SIZE windows, no verdict',
    'bios/bootstate/bootstate|probe: prints the state a program is entered with, loops forever, no verdict',
    'bus/dev8-readback/dev8-readback|probe: prints DEV8 Delay/Size readbacks, no verdict',
    'gte/store-delay/gte-store-delay|probe: prints which value each GTE access sees, no verdict',
    'dma/chopping/dma-chopping|probe: prints CPU progress during a chopped DMA2 transfer, no verdict',
    'dma/f8fc/dma-f8fc|probe: prints 1F8010F8h/1F8010FCh around DMA transfers, no verdict',
    'bus/exp2-width/exp2-width|probe: prints every access width to the EXP2 region, no verdict',
    'gpu/info8/gpu-info8|probe: prints GP1(10h) index 08h readings, no verdict',
    'mdec/roundtrip/mdec-roundtrip|needs a job file over pcdrv, no verdict',
    'gpu/scanline-timing/scanline-timing|probe: prints scanline and frame lengths, loops forever, no verdict',
    'spu/capring/spu-capring|probe: prints capture ring readings, no verdict',
    'spu/envx/spu-envx|probe: prints ENVX readings beside the expected values, always exits 0',
    'spu/revread/revread|graded on the digital audio tap, loops forever, no verdict',
    'spu/revstream/revstream|reverb stimulus for the digital audio tap: loops forever, no verdict',
    'tooling/stack-bounds/stack-bounds|emulator stack-bounds command (pcsx-redux#2510), no hardware verdict',
    'tooling/stack-bounds-churn/stack-bounds-churn|emulator stack-bounds command (pcsx-redux#2510), no hardware verdict',
    'tooling/stack-bounds-trip/stack-bounds-trip|emulator stack-bounds command (pcsx-redux#2510), expects Redux to exit 251, no hardware verdict',
    'tooling/stack-bounds-heap/stack-bounds-heap|emulator heap vs stack-bounds check (pcsx-redux#2551), expects Redux to exit 251, no hardware verdict',
    'tooling/stack-bounds-heap-quiet/stack-bounds-heap-quiet|emulator heap vs stack-bounds check (pcsx-redux#2551), no hardware verdict',
    'tooling/get-random/get-random|emulator get-random command, reads the dev board SRAM and checks a refused ROM write, no hardware verdict',
    'tooling/report-scratchpad/report-scratchpad|emulator report command with the report in the scratchpad, no hardware verdict',
    'psyqo/cdrom-status/cdrom-status|opens and closes the lid from the emulator (setup.lua)',
    'tooling/profiler/profiler|fixture for the emulator call-path profiler, checks nothing itself, no hardware verdict',
];
for (const d of ['display-area-y', 'fast-fill-h-quirk', 'fast-fill-y', 'gp1-09-matrix']) {
    SKIPS.push(`gpu/2mb-vram/${d}/${d}|probe for 2MB-VRAM hardware: loops forever, no verdict`);
}
for (const d of ['drawing-area-y', 'drawing-offset-y', 'gate-flip-queued', 'primitives-cross', 'texpage-upper',
                 'transfer-h-quirk', 'transfer-wrap-y', 'vram-blit-y', 'vram-transfers-y']) {
    SKIPS.push(`gpu/2mb-vram/${d}/${d}|needs 2MB-VRAM hardware, the pinned consoles have 1MB`);
}
for (const d of ['bank-probe', 'clut-y-fold']) {
    SKIPS.push(`gpu/2mb-vram/${d}/${d}|only reports whether there is a second VRAM bank, and the pinned consoles have 1MB`);
}

// Ticket failure codes that say nothing about the program. The lower-case
// ones are the coordinator's own (scheduler.ts); RUNNER_LOST and ABORTED are
// verdicts a failure can be derived from.
const INFRA = new Map([
    ['heartbeat_timeout', 'runner heartbeat lost'],
    ['lease_timeout', 'lease hard deadline expired'],
    ['runner_lost', 'runner lost'],
    ['RUNNER_LOST', 'runner lost'],
    ['queue_timeout', 'never got a console'],
    ['cancelled', 'ticket cancelled'],
    ['stop_requested', 'operator stopped the run'],
    ['aborted', 'run aborted'],
    ['ABORTED', 'run aborted'],
]);

function warning(envelope, code) {
    return ((envelope && envelope.warnings) || []).find((w) => w.code === code);
}

// One ticket, terminal or not, to {kind, state, detail}. kind is pass, test
// or infra; state is the commit status it maps to. Anything not positively
// recognised as the program's own verdict is infra.
function classify(ticket, envelopes) {
    const envelope = (envelopes || []).slice(-1)[0];
    const infra = (detail) => ({ kind: 'infra', state: 'error', detail });
    const test = (detail) => ({ kind: 'test', state: 'failure', detail });
    if (!ticket || !ticket.state) return infra('ticket unreadable');
    if (ticket.state === 'DONE') {
        const verdict = envelope && envelope.verdict;
        if (verdict === 'PASS') return { kind: 'pass', state: 'success', detail: 'pass' };
        if (verdict === 'FAIL') {
            const w = warning(envelope, 'NONZERO_EXIT');
            return test(w ? w.message : 'FAIL');
        }
        return infra(`DONE with verdict ${verdict || 'none'}`);
    }
    if (ticket.state !== 'FAILED') return infra(`still ${ticket.state}`);
    // A program that ran to completion and failed can still leave the ticket
    // FAILED. Its own FAIL verdict is the answer, whatever the ticket says.
    if (envelope && envelope.verdict === 'FAIL') {
        const w = warning(envelope, 'NONZERO_EXIT');
        return test(w ? w.message : 'FAIL');
    }
    const failure = ticket.failure;
    // A runner that throws mid-dispatch reports RUNNER_ERROR as a state
    // update, which leaves the ticket FAILED with no failure attached.
    if (!failure || !failure.code) return infra('runner error');
    if (INFRA.has(failure.code)) return infra(`${failure.code}: ${INFRA.get(failure.code)}`);
    // Upper case is the runner's verdict for the program (unirom-driver.ts).
    if (failure.code === 'TIMEOUT' && warning(envelope, 'NO_HALT')) return test('never reached its exit break');
    if (failure.code === 'ERROR') {
        const stopped = warning(envelope, 'PROGRAM_STOPPED');
        if (stopped) return test(stopped.message);
        if (warning(envelope, 'EXIT_CODE_UNREAD')) return infra('halted, exit code unread');
    }
    return infra(`unclassified ${failure.code}`);
}

// All tickets to the one commit status. A program's own failure outranks
// infra, but infra never turns into a failure: with no failing test and any
// infra outcome, the status is error.
function summarize(results) {
    const count = (k) => results.filter((r) => r.kind === k);
    const fails = count('test');
    const infra = count('infra');
    const passed = count('pass').length;
    const names = (list) => list.map((r) => r.name).join(' ');
    const lost = infra.length ? `, ${infra.length} without a result` : '';
    let state = 'success';
    let description = `${passed}/${results.length} passed on ${REVISIONS.join(', ')}`;
    if (fails.length) {
        state = 'failure';
        description = `${fails.length} failed${lost}: ${names(fails)}`;
    } else if (infra.length) {
        state = 'error';
        // Count each distinct cause: one stuck ticket must not label the rest.
        const causes = new Map();
        for (const r of infra) {
            const cause = r.detail.split(':')[0];
            causes.set(cause, (causes.get(cause) || 0) + 1);
        }
        const summary = [...causes].map(([c, n]) => `${c} x${n}`).join(', ');
        description = `INFRASTRUCTURE (${infra.length}): ${summary}`;
    }
    if (results.length === 0) {
        state = 'error';
        description = 'nothing was submitted';
    }
    if (description.length > 140) description = description.slice(0, 137) + '...';
    return { state, description };
}

function hwtest(args) {
    try {
        return JSON.parse(execFileSync('npx', [...CLI, ...args, '--json'], {
            encoding: 'utf8',
            stdio: ['ignore', 'pipe', 'pipe'],
            maxBuffer: 64 * 1024 * 1024,
            timeout: 150 * 1000,
        }));
    } catch (e) {
        if (e.stderr) process.stderr.write(e.stderr);
        // "error: <code>: <message>" is an answer. "error: fetch failed" is none.
        const code = /^error: (\w+):/m.exec(e.stderr || '');
        e.code = code ? code[1] : 'no answer';
        throw e;
    }
}

// Whether the same request would end the same way again.
function isRefusal(code) {
    return /^(auth_|forbidden|invalid|unknown_|http_4|E[A-Z]+$)/.test(code);
}

async function submit(args, deadline) {
    for (let attempt = 1; ; attempt++) {
        try {
            return hwtest(args);
        } catch (e) {
            if (attempt === SUBMIT_ATTEMPTS || isRefusal(e.code) || Date.now() > deadline) throw e;
            await new Promise((resolve) => setTimeout(resolve, POLL_MS));
        }
    }
}

function listed(root) {
    const problems = [];
    const known = new Set([...TESTS.map((t) => t.split(';')[1]), ...SKIPS.map((s) => s.split('|')[0])]);
    const found = [];
    const walk = (dir) => {
        for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
            const p = path.join(dir, e.name);
            if (e.isDirectory()) walk(p);
            else if (e.name.endsWith('.ps-exe')) found.push(path.relative(root, p).replace(/\.ps-exe$/, ''));
        }
    };
    walk(root);
    for (const f of found) if (!known.has(f)) problems.push(`UNLISTED: tests/${f}.ps-exe is neither run nor skipped`);
    for (const k of known) if (!found.includes(k)) problems.push(`MISSING: tests/${k}.ps-exe was not built`);
    return problems;
}

// The manifest gate's problems to a results file. A refusal is neither a
// regression nor a sick farm: nothing was submitted, and the fix is a line in
// TESTS or SKIPS above.
function refusal(problems) {
    const names = (tag) => problems.filter((p) => p.startsWith(`${tag}: `)).map((p) => p.split(' ')[1]);
    const unlisted = names('UNLISTED');
    const missing = names('MISSING');
    const parts = [];
    if (unlisted.length) parts.push(`${unlisted.length} unlisted`);
    if (missing.length) parts.push(`${missing.length} not built`);
    const description = `MANIFEST REFUSED: ${parts.join(', ')}, see hwfarm.js TESTS/SKIPS`;
    return { summary: { state: 'error', description }, refused: { unlisted, missing }, results: [] };
}

async function run(argv) {
    let out = 'hwfarm-results.json';
    const only = [];
    for (let i = 0; i < argv.length; i++) {
        if (argv[i] === '--out') out = argv[++i];
        else only.push(argv[i]);
    }
    const names = new Set(TESTS.map((t) => t.split(';')[0]));
    const unknown = only.filter((name) => !names.has(name));
    if (unknown.length) {
        console.error(`not in TESTS: ${unknown.join(' ')}`);
        process.exit(2);
    }
    const problems = only.length ? [] : listed('tests');
    problems.forEach((p) => console.log(p));
    if (problems.length) {
        // Exit 2 fails the job. The results file carries the refused names so
        // the workflow can open an issue and the status can say what happened.
        fs.writeFileSync(out, JSON.stringify(refusal(problems), null, 2));
        process.exit(2);
    }

    const tests = TESTS.map((t) => t.split(';')).filter(([name]) => !only.length || only.includes(name));
    const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'hwfarm-'));
    // The feature sits in the job file beside the revisions, so the whole
    // capabilityRequest is in one place.
    const jobFile = (feature) => {
        const file = path.join(tmp, feature ? `job-${feature}.json` : 'job.json');
        const capabilityRequest = { consoleRevisions: REVISIONS };
        if (feature) capabilityRequest.requiredFeatures = [feature];
        fs.writeFileSync(file, JSON.stringify({ capabilityRequest }));
        return file;
    };
    const key = `${process.env.GITHUB_SHA || 'local'}-${process.env.GITHUB_RUN_ID || Date.now()}-${process.env.GITHUB_RUN_ATTEMPT || 1}`;

    const start = Date.now();
    const results = [];
    let without = 0;
    for (const [name, exe, feature] of tests) {
        if (without >= GIVE_UP_AFTER || Date.now() > start + SUBMIT_MS) {
            results.push({ name, kind: 'infra', state: 'error', detail: 'not submitted' });
            continue;
        }
        const args = ['submit', '--exe', `tests/${exe}.ps-exe`, '--manifest', jobFile(feature), '--pool', 'ps1',
                      '--exclude-feature', 'flaky', '--priority', 'CI', '--run-seconds', String(RUN_SECONDS),
                      '--total-seconds', String(TOTAL_SECONDS), '--idempotency-key', `${key}-${name}`];
        console.log(`hwtest ${args.join(' ')}`);
        try {
            const submitted = await submit(args, start + SUBMIT_MS);
            without = 0;
            const required = ((submitted.jobSpec || {}).capabilityRequest || {}).requiredFeatures || [];
            if (feature && !required.includes(feature)) {
                // Not graded as the test's result: it may be running on the wrong console.
                results.push({ name, ticketId: submitted.ticket.ticketId, kind: 'infra', state: 'error',
                               detail: `feature lost: asked ${feature}, job requires "${required.join(',')}"` });
                continue;
            }
            results.push({ name, ticketId: submitted.ticket.ticketId });
            console.log(`${name}: ${submitted.ticket.ticketId}${feature ? ` (${feature})` : ''}`);
        } catch (e) {
            without++;
            results.push({ name, kind: 'infra', state: 'error', detail: `submit failed (${e.code})` });
        }
    }

    // The ticket is the durable handle, not the client: poll its state until
    // terminal. TOTAL_SECONDS bounds it on the farm side (queue_timeout); the
    // extra margin here covers the coordinator's own reaping.
    const deadline = Math.min(Date.now() + (TOTAL_SECONDS + 600) * 1000, start + RUN_MS);
    for (const r of results) {
        if (!r.ticketId || r.kind) continue;
        // Out of time: one look at each ticket, as long as the farm answers.
        if (Date.now() > start + RUN_MS * 1.08) {
            Object.assign(r, { kind: 'infra', state: 'error', detail: 'out of time' });
            continue;
        }
        let ticket;
        for (;;) {
            try {
                ticket = hwtest(['status', r.ticketId]);
            } catch (e) {
                ticket = undefined;
            }
            if ((ticket && ['DONE', 'FAILED'].includes(ticket.state)) || Date.now() > deadline) break;
            await new Promise((resolve) => setTimeout(resolve, POLL_MS));
        }
        // A terminal ticket can come back with no envelope when the result
        // call fails, and that reads as "verdict none". Ask again before
        // grading it as infra.
        let envelopes = [];
        for (let attempt = 0; attempt < 6 && envelopes.length === 0; attempt++) {
            if (attempt) await new Promise((resolve) => setTimeout(resolve, POLL_MS));
            try {
                envelopes = hwtest(['result', r.ticketId]).resultEnvelopes || [];
            } catch (e) {
                console.log(`${r.name}: result ${r.ticketId} failed: ${e.message.split('\n')[0]}`);
            }
            if (!ticket || !['DONE', 'FAILED'].includes(ticket.state)) break;
        }
        Object.assign(r, classify(ticket, envelopes));
        const last = envelopes[envelopes.length - 1];
        // Only a runner-written envelope measures the console; a synthesized
        // one names the revision that was asked for and runner "unknown".
        if (last && last.runner && last.runner.runnerId !== 'unknown') r.console = last.console && last.console.consoleRevision;
        console.log(`${r.kind.toUpperCase()} ${r.name} ${r.ticketId} ${r.console || '-'}: ${r.detail}`);
    }

    const summary = summarize(results);
    fs.writeFileSync(out, JSON.stringify({ summary, results }, null, 2));
    console.log(`\n${summary.state}: ${summary.description}`);
    // The nightly job runs without names and reads the results file; a
    // nonzero exit there would fail its step.
    if (only.length && summary.state !== 'success') process.exitCode = 1;
}

const OUTAGE_TITLE = 'hwfarm nightly: no full result';

// Whether tests had no result, from the status of a run: summarize() above.
function isPartial({ state, description }) {
    return state === 'error' || /^\d+ failed, \d+ without a result/.test(description);
}

// A status reaches nobody, so the second night in a row with tests without a
// result opens an issue, each night after that comments on it, and a night with
// all results closes it. Called for main only, with the summary of this run.
async function reportOutage({ github, context, summary }) {
    const repo = context.repo;
    const nights = [{ url: runUrl(context, context.runId), sha: context.sha, ...summary }];
    if (isPartial(summary)) {
        const runs = await github.rest.actions.listWorkflowRuns({ ...repo, workflow_id: 'hwfarm.yml', branch: 'main',
            status: 'completed', per_page: 20 });
        for (const past of runs.data.workflow_runs) {
            if (past.id === context.runId) continue;
            const url = runUrl(context, past.id);
            const statuses = await github.rest.repos.listCommitStatusesForRef({ ...repo, ref: past.head_sha, per_page: 100 });
            // The newest is first. A run that found a result already there has none.
            const status = statuses.data.find((s) => s.context === 'hwfarm/ps1' && s.target_url === url && s.state !== 'pending');
            if (!status) continue;
            if (!isPartial(status)) break;
            nights.push({ url, sha: past.head_sha, state: status.state, description: status.description });
        }
    }
    const open = await github.rest.issues.listForRepo({ ...repo, state: 'open', creator: 'github-actions[bot]', per_page: 100 });
    const issue = open.data.find((i) => i.title === OUTAGE_TITLE);
    const line = (n) => `- [${n.sha.slice(0, 12)}](${n.url}): ${n.description}`;
    if (!isPartial(summary)) {
        if (!issue) return 'nothing';
        await github.rest.issues.createComment({ ...repo, issue_number: issue.number, body: `Every test has a result again.\n\n${line(nights[0])}` });
        await github.rest.issues.update({ ...repo, issue_number: issue.number, state: 'closed' });
        return 'closed';
    }
    if (issue) {
        await github.rest.issues.createComment({ ...repo, issue_number: issue.number, body: line(nights[0]) });
        return 'commented';
    }
    if (nights.length < 2) return 'first night';
    await github.rest.issues.create({ ...repo, title: OUTAGE_TITLE,
        body: `The last ${nights.length} runs of the hardware farm did not give a result for every test:\n\n${nights.map(line).join('\n')}` });
    return 'opened';
}

function runUrl(context, id) {
    return `${context.serverUrl}/${context.repo.owner}/${context.repo.repo}/actions/runs/${id}`;
}

module.exports = { classify, summarize, listed, refusal, reportOutage, TESTS, SKIPS, REVISIONS };

if (require.main === module) {
    const [cmd, ...rest] = process.argv.slice(2);
    if (cmd === 'check') {
        // The manifest gate alone, against the built tree, with nothing
        // submitted. Run on every PR so an unlisted test fails there.
        const problems = listed('tests');
        problems.forEach((p) => console.log(p));
        if (problems.length) process.exit(2);
        console.log(`hwfarm manifest OK: ${TESTS.length} run, ${SKIPS.length} skipped`);
        process.exit(0);
    }
    if (cmd === 'list') {
        for (const t of TESTS) console.log(t.split(';')[1]);
        for (const s of SKIPS) console.log(s.split('|')[0]);
        process.exit(0);
    }
    if (cmd !== 'run') {
        console.error('usage: hwfarm.js run [--out results.json] [name...] | hwfarm.js check | hwfarm.js list');
        process.exit(2);
    }
    run(rest).catch((e) => {
        console.error(e);
        process.exit(1);
    });
}
