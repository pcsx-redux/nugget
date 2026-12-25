# tests

Every test lives in `tests/<group>/<test>/`, builds a ps-exe from its own `Makefile`, and is listed in `run-emulator.sh` (run or skipped, with the reason) and in `.github/scripts/hwfarm.js`; `check-lists.sh` names what is missing from either. `make -C tests all PCSX_TESTS=true` builds them all; `common.mk` holds what every test shares and `runtime/` is the code linked into each one.

| Group | What goes in it |
|---|---|
| `bios/` | the kernel and BIOS services: exe loading, boot state, BIOS memory card calls, the shell |
| `bus/` | the memory control registers and bus behaviour: DEV2/DEV8/EXP2 widths, Delay/Size, MMIO write masking, load timings |
| `cdrom/` | the CD-ROM controller and what streams from it |
| `cpu/` | the R3000A and cop0: branches, delay slots, caches, SR/Cause, multiply timing |
| `dma/` | the DMA controller itself; GPU-side DMA tests sit in `gpu/` |
| `gpu/` | the GPU: commands, GPUSTAT, FIFO, DMA to the GPU, timing, 2MB VRAM |
| `gpu/raster/` | rasterizer characterization, one directory per subject; shared helpers in `gpu/raster/common/` |
| `gte/` | the GTE: instructions, latencies, store and write-to-use delays |
| `libc/` | the C library: heap, allocator, string functions, memcpy/memset and their unroll sweep |
| `mdec/` | the MDEC and the BS decoder |
| `psyqo/` | tests that build against psyqo and check psyqo's own behaviour |
| `pocketstation/` | the PocketStation itself: its ARM CPU, memory map, IR and LCD, reached from the PS1 through the memory card port |
| `sio/` | serial ports: memory cards, multitap, rumble, tap cards, SIO1 |
| `spu/` | the SPU, and the players that drive it |
| `timers/` | the root counters |
| `tooling/` | the debugging tools: allocation tracking, msan, pcdrv, the profiler, stack bounds |

A test named after its group (`cpu/cpu`, `gte/gte`, `spu/spu`, ...) is that unit's general suite. Directories do not repeat the group (`gpu/fifo`), but the ps-exe keeps a name unique across the tree (`gpu/fifo/gpu-fifo.ps-exe`, `gpu/raster/lines/gpu-raster-lines.ps-exe`), since the run lists and the hardware farm key on it.

A cester or snitch test writes its results as XML when the PCDRV host passes it the arguments `--reporter xml --out <file>`: JUnit from cester, Catch2 from snitch. With PCSX-Redux: `-pcdrv -pcdrvbase <dir> -guestarg=--reporter -guestarg=xml -guestarg=--out -guestarg=report.xml`.
