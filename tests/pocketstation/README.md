# PocketStation tests

This test needs a real PocketStation in one of the two memory card slots, awake and docked. Without one, every case fails. It reads the memory of the PocketStation from the PS1 through a memory card command (5Bh) that the kernel of the PocketStation answers. An emulator needs the ARM CPU, the registers and a kernel of the PocketStation for that, so leave this group for last. Build it without `PCSX_TESTS=true`, which skips every case.

The test gives a pass or fail and also prints what it read. It was measured on one PocketStation with kernel C110. The normal build only reads. Two build options write to the PocketStation: `POCKETSTATION_TIMER=true` to a timer, `POCKETSTATION_WRITES=true` to RAM and to addresses without a register.

| Test | What it checks | Importance | Origin |
|---|---|---|---|
| [`memmap`](memmap/) | What the PocketStation returns at addresses without a register: zero, a copy of a register, or the last word read from the screen memory, depending on the block. Also the clock, the flash wait registers and the extra flash. See [RESULTS.md](memmap/RESULTS.md). | `3`: no game known | psx-spx did not know if these addresses are copies of a register ([psx-spx#111](https://github.com/psx-spx/psx-spx.github.io/issues/111), [nugget#44](https://github.com/pcsx-redux/nugget/pull/44)) |
