# tests

Every test lives in `tests/<group>/<test>/`, builds a ps-exe from its own `Makefile`, and is listed in `run-emulator.sh` (run or skipped, with the reason), in `.github/scripts/hwfarm.js` and in the README of its group; `check-lists.sh` names what is missing from any of them. `make -C tests all PCSX_TESTS=true` builds them all; `common.mk` holds what every test shares and `runtime/` is the code linked into each one.

## Where to start if you write an emulator

A README in each group says for every test what it checks, how much that matters to games, and where the test came from. The levels:

1. Games break without it, or most of the games measured use it and a wrong result is easy to see.
2. Some games or homebrew depend on it or use it, or it shows as a glitch.
3. Exact hardware behavior that no game is known to need.

Levels 1 and 2 name the game, the issue, the ordinary code or the count of games that they rest on. A level 3 row is not a proof that no game needs it.

### How use was measured

237 PAL games ran for 9000 frames each, about three minutes, in a build of PCSX-Redux that counts GPU commands, DMA, CD-ROM and MDEC commands, SPU and timer registers, and the GTE commands in the code that runs. START, CROSS and a few other buttons were pressed all the time, to get through menus and into the game. A small program that sends a known number of each kind checked the counter first. A GPU feature counts for a game if it is used in at least three frames, everything else if it is used once.

The counts are lower bounds, since a game may use more later on. They say that a feature is used, not that its exact rounding or timing matters.

### Order

Level 1 first, in this order:

1. `cpu/`: [`cpu`](cpu/cpu/), [`load-delay`](cpu/load-delay/), [`icache`](cpu/icache/)
2. `dma/` and `timers/`: [`dma`](dma/dma/), [`timers`](timers/timers/)
3. `gpu/`: [`gpustat-cmd-ready`](gpu/gpustat-cmd-ready/), [`vblank-irq`](gpu/vblank-irq/), [`fbrect`](gpu/fbrect/), [`dma-node`](gpu/dma-node/), then [`edges-clipping`](gpu/raster/edges-clipping/), [`texture-basic`](gpu/raster/texture-basic/), [`semi-gate`](gpu/raster/semi-gate/), [`abr-matrix`](gpu/raster/abr-matrix/), [`gouraud-color`](gpu/raster/gouraud-color/), [`affine`](gpu/raster/affine/), [`quad-flat`](gpu/raster/quad-flat/) and [`lines`](gpu/raster/lines/) of `gpu/raster/`
4. `gte/`: [`gte`](gte/gte/), [`read-delay`](gte/read-delay/), [`write-to-use`](gte/write-to-use/)
5. `cdrom/`: [`host-ports`](cdrom/host-ports/), [`commands`](cdrom/commands/), [`reading`](cdrom/reading/)
6. `sio/`: [`card-commands`](sio/card-commands/), [`pad-config`](sio/pad-config/), [`card-write`](sio/card-write/)
7. `spu/`: [`endmute`](spu/endmute/), [`irqrefire`](spu/irqrefire/), [`endredirect`](spu/endredirect/), [`spu`](spu/spu/)
8. `mdec/`: [`status`](mdec/status/)
9. `bus/`: [`partial-writes`](bus/partial-writes/), [`narrow-loads`](bus/narrow-loads/)

Then the other tests of level 1 in each group. `bios/` is for those who write a BIOS or replace its calls. `psyqo/`, `libc/` and `tooling/` mostly check the code of this repository.

A test is a plain ps-exe that needs nothing from PCSX-Redux. Exceptions are most of `tooling/`, and tests whose row says so. It prints with the BIOS function putchar (B0h, function 3Dh), so show that output. Most print a summary at the end, such as `Synthesis: SUCCESS Tests: 32 | Passing: 32 | Failing: 0`; the pattern for each test is in `run-emulator.sh`. After that they run `break` with code 4 and the exit code in $a0. Build them without `PCSX_TESTS=true`: that setting leaves out the cases that PCSX-Redux fails.

## Groups

| Group | What goes in it |
|---|---|
| [`bios/`](bios/) | the BIOS: kernel calls, C library, memory card and CD-ROM file systems, the start from a disc, the shell |
| [`bus/`](bus/) | the memory control registers and bus behaviour: DEV2/DEV8/EXP2 widths, Delay/Size, MMIO write masking, load timings |
| [`cdrom/`](cdrom/) | the CD-ROM controller and what streams from it |
| [`cpu/`](cpu/) | the R3000A and cop0: branches, delay slots, caches, SR/Cause, multiply timing |
| [`dma/`](dma/) | the DMA controller itself; GPU-side DMA tests sit in `gpu/` |
| [`gpu/`](gpu/) | the GPU: commands, GPUSTAT, FIFO, DMA to the GPU, timing, 2MB VRAM |
| [`gpu/raster/`](gpu/raster/) | rasterizer characterization, one directory per subject; shared helpers in `gpu/raster/common/` |
| [`gte/`](gte/) | the GTE: instructions, latencies, store and write-to-use delays |
| [`libc/`](libc/) | the C library: heap, allocator, string functions, memcpy/memset and their unroll sweep |
| [`mdec/`](mdec/) | the MDEC and the BS decoder |
| [`psyqo/`](psyqo/) | tests that build against psyqo and check psyqo's own behaviour |
| [`pocketstation/`](pocketstation/) | the PocketStation itself: its ARM CPU, memory map, IR and LCD, reached from the PS1 through the memory card port |
| [`sio/`](sio/) | serial ports: memory cards, multitap, rumble, tap cards, SIO1 |
| [`spu/`](spu/) | the SPU, and the players that drive it |
| [`timers/`](timers/) | the root counters |
| [`tooling/`](tooling/) | the debugging tools: allocation tracking, msan, pcdrv, the profiler, stack bounds |

A test named after its group (`cpu/cpu`, `gte/gte`, `spu/spu`, ...) is that unit's general suite. Directories do not repeat the group (`gpu/fifo`), but the ps-exe keeps a name unique across the tree (`gpu/fifo/gpu-fifo.ps-exe`, `gpu/raster/lines/gpu-raster-lines.ps-exe`), since the run lists and the hardware farm key on it.

A cester or snitch test writes its results as XML when the PCDRV host passes it the arguments `--reporter xml --out <file>`: JUnit from cester, Catch2 from snitch. With PCSX-Redux: `-pcdrv -pcdrvbase <dir> -guestarg=--reporter -guestarg=xml -guestarg=--out -guestarg=report.xml`.
