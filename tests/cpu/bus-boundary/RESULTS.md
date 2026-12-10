# bus-boundary results

Measured 2026-12-10 on SCPH-1001 (#0), SCPH-5501 (#3, #4), SCPH-7001 (#5) and
SCPH-9002 (#6), two full passes each (the second after making the bus_op
struct static, see below). SCPH-1000 #2 failed on farm infrastructure three
times (`RUNNER_ERROR: monitor: no PONG and no bootstrap configured`). The
DTL-H2700 tickets never left QUEUED. No console hung on any arm.

Boot state on every console: BCC 0001E988h, DEV0..COM_DELAY
1F000000 1F802000 0013243F 00003022 0013243F 200931E1 00020843 00080777
00031125 (SCPH-9002: CD-ROM 00020943h, COM 0000132Ch). DEV8 (EXP2) size 8,
which tests/runtime/crt0.s sets. RAM_SIZE (1F801060h) reads AC4F0B88h
(SCPH-1001: AC4F0B80h). The upper half is garbage, as documented.

## Bus errors

Every bus error below is the same on all five consoles: one exception, Cause
0000001Ch (DBE), EPC = the address of the access + 4, for loads and stores
alike. BadVaddr is not written. It holds one constant per console for the
whole run (1001 FFFFFFFFh, 5501#3 0, 5501#4 13184218h, 7001 16822000h,
9002 3FBBEFDDh) and never equals the access address.

## Scratchpad edge

| access | result |
|---|---|
| lw 1F8003FCh | reads the scratchpad word (control) |
| lw 1F800400h, 9F800400h, 1F800800h, 1F800FFCh | DBE |
| sw 1F800400h, 1F800FFCh | DBE, scratchpad words 0 and 3FCh unchanged |
| lw BF800000h, BF800400h (KSEG1) | DBE |

So an SCPH-1001 that prints nothing after a load at 1F800400h with no
exception handler of its own has taken a DBE into the BIOS handler.

## I/O and EXP gaps (boot configuration, nothing reconfigured)

| address | result |
|---|---|
| 1F801024h (past COM_DELAY), 1F801064h (past RAM_SIZE) | DBE |
| 1F801130h (past timer 2) | reads 0, no DBE |
| 1F801200h, 1F801830h, 1F801A00h (lw and sw where run) | DBE |
| 1F801C00h (SPU voice 0, control) | SPU data, differs per console |
| 1F801E80h, 1F801FFCh (SPU area past the registers) | FFFFFFFFh, no DBE |
| 1F802000h, 1F802080h (EXP2, inside the 256-byte DEV8 window) | FFFFFFFFh, no DBE |
| 1F802100h, 1F802FFCh, 1F803000h, 1F803FFCh (past the DEV8 window) | DBE (sw 1F803000h too) |
| 1F000000h (EXP1) | 0 (SCPH-9002: FFFFFFFFh) |
| 1F07FFFCh (EXP1, last word of the 512KB DEV0 window) | FFFFFFFFh |
| 1F080000h, 1F7FFFFCh (EXP1 past the DEV0 window) | DBE |
| 1FA00000h (EXP3) | FFFFFFFFh, no DBE |
| 1FA7FFFCh (EXP3) | DBE |
| 1FC7FFFCh (last BIOS word, control) | 423E0404h |
| 1FC80000h (lw and sw), 1FD00000h | DBE |

The EXP1, EXP2 and BIOS edges sit where the DEVn Delay/Size registers put
them (DEV0 and DEV2 size 13h = 512KB, DEV8 size 8 = 256 bytes). The DEV1
size field is 0 (00003022h), and EXP3 answers at 1FA00000h but not at
1FA7FFFCh. Where the EXP3 window actually ends was not probed.

## RAM edge, boot RAM_SIZE

KUSEG, KSEG0 and KSEG1 behave identically. lw/sw at 001FFFFCh, 00200000h
and 007FFFFCh reach the 2MB chip, with the address taken modulo 2MB (the
witness words show which physical word was read or written). lw/sw at
00800000h raise DBE, and the store changes nothing.

## RAM_SIZE windows

Bits 11-8 written as listed. The rest of the boot value is kept, including
bit 3. P = a word in BSS below 1MB. Columns are loads at P + n MB, and "past
/RAS0" is the store at the first MB past the /RAS0 bank.

| bits 11-8 | banks | 0 | 1 | 2 | 3 | 4 | 6 | 8 | 12 | store past /RAS0 |
|---|---|---|---|---|---|---|---|---|---|---|
| 1011 (boot) | 8MB | P | P+1M | P | P+1M | P | P | DBE | DBE | DBE (at 8M) |
| 1000 | 2MB | P | P+1M | DBE | DBE | DBE | DBE | DBE | DBE | DBE (at 2M) |
| 0011 | 4MB | P | P+1M | P | P+1M | DBE | DBE | DBE | DBE | DBE (at 4M) |
| 0111 | 4MB+4MB | P | P+1M | P | P+1M | FFFFFFFFh | FFFFFFFFh | DBE | DBE | no DBE, nothing written (at 4M) |
| 1100 | 2MB+2MB | P | P+1M | FFFFFFFFh | FFFFFFFFh | DBE | DBE | DBE | DBE | no DBE, nothing written (at 2M) |
| 1111 | 8MB+8MB | P | P+1M | P | P+1M | P | P | FFFFFFFFh | FFFFFFFFh | no DBE, nothing written (at 8M) |
| 0000 | 1MB | P | DBE | DBE | DBE | DBE | DBE | DBE | DBE | DBE (at 1M) |
| 0100 | 1MB+1MB | P | FFFFFFFFh | DBE | DBE | DBE | DBE | DBE | DBE | no DBE, nothing written (at 1M) |

- Past the configured banks the access raises DBE. The 8MB limit at boot comes
  from RAM_SIZE, not from fixed decoding: under 1111, 00800000h-00FFFFFFh
  does not raise DBE.
- An enabled /RAS1 with no chip on it reads FFFFFFFFh and drops stores, with
  no DBE.
- Inside /RAS0 the 2MB chip mirrors every 2MB (address modulo 2MB), as with
  the boot setting.
- Under the 1MB settings, P+1MB does not alias P: it raises DBE (0000) or
  goes to the empty /RAS1 (0100).

The probe restored RAM_SIZE after every arm and serial output continued, on
every console.

## pcsx-redux (interpreter, OpenBIOS; build bc94041bb, branch drawtime-2916-fix)

No arm raises an exception in Redux. Where silicon raises DBE, Redux loads
return 0 (scratchpad edge, I/O gaps, 1F802100h+, EXP3) or FFFFFFFFh (past
RAM, 1FC80000h+, EXP1 past 1F07FFFFh), and stores are dropped. Other
differences:
- lw BF800000h returns the scratchpad word, and lw BF800400h returns the value
  of the earlier sw 1F800400h. Redux maps a scratchpad that has no 1KB limit
  and is reachable through KSEG1.
- 1F801E80h-1F802000h read 0 (silicon FFFFFFFFh). 1F802080h returns 58534350h
  (the Redux ID register). 1F801C00h reads 0.
- 1FC7FFFCh reads 0 (OpenBIOS, not a retail BIOS; not a gap).
- EXP1 1F000000h reads FFFFFFFFh (silicon 0 on four consoles, FFFFFFFFh on
  the 9002).
- RAM_SIZE windows: Redux narrows the window (FFFFFFFFh past it, no DBE), but
  maps an enabled /RAS1 onto the RAM mirror. Under 0111 it reads P at 4M/6M
  and the store at 4M lands on P. Under 1100 and 0100 it reads P/P+1M where
  silicon reads FFFFFFFFh and writes the store into RAM. Under 1111 its window
  stops at 8MB (FFFFFFFFh), which matches silicon's values.

## Method

Each arm runs from KSEG1 with IRQs masked. The 80000080h vector is pointed at
bus_handler, and i-cache line 8 is invalidated before and after the access,
so the vector is fetched from RAM. A bus error is caught and the access
skipped. The witness words are seeded before the arm and read back after it,
and the originals are restored. RAM_SIZE is written, read back, accessed and
restored, all inside probe.s, with nothing in between touching RAM above 1MB.

First-pass trap, fixed before the second pass: the BusOp struct was a stack
local (near 801FFFxxh). Under 0000 the probe's own store into that struct
raised the DBE (EPC = the instruction after that store), and the arm's access
was skipped. Under 0100 the store went to the empty /RAS1 and was lost. Any
probe that narrows RAM_SIZE must keep every memory operand below the
narrowest window.

Logs: /storage/fleet-tmp/rix/bus-boundary-farm/ (bb1-* first pass, bb2-*
second pass, redux.log and redux-v2.log for Redux on the same exes, submit-*
for the tickets).
