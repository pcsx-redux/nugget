# GTE input-register latency probe

Per-input-register hardware latency tests for the PS1 GTE. For each
(instruction, input register), measures the smallest `N` such that an
`MTC2` to that register `N` nops after the GTE instruction does **not**
change the GTE's output.

The code does not run from the i-cache, and `N` comes out too small for code
that does. For the distance a program has to keep, use
[../latency-cached](../latency-cached/RESULTS.md).

## Methodology

1. Set the test scene (all GTE inputs to known baseline values).
2. Issue the GTE instruction (e.g. `cop2 NCCT(1, 1)`).
3. Insert exactly `N` nops.
4. `mtc2` a wildly different "canary" value into the target input register.
5. Drain (60 nops) so the GTE has fully completed.
6. Read RGB FIFO, MAC1/2/3, FLAG.
7. Compare to the baseline (canary lands long after completion).

The smallest `N` for which the result equals the baseline is the latch
boundary.

`MTC2`/`CTC2` does not stall while a GTE op is in flight. `LWC2` is not
covered here.

Each sweep runs twice and the first run is discarded, but one sweep is larger
than the i-cache, so the second run has the same line fills as the first. IRQs
are masked across the sweep.

## Hardware results (SCPH-5501)

NCCT(sf=1, lm=1):

| Input register | Boundary `N` |
|----------------|-------------:|
| VXY0           |            0 |
| VXY1           |            1 |
| VXY2           |            3 |
| VZ0            |            2 |
| VZ1            |            2 |
| VZ2            |            4 |
| RGBC           |           13 |

These depend on the line fills. From the i-cache, VZ2 is read until `N=11` and
RGBC until `N=33` (color) and `N=35` (CODE), once for each vertex.

## Build

```
make -C tests/gte/latency TYPE=ps-exe
```

Produces `gte-latency.ps-exe`. Upload via Unirom + psxup.py and capture
serial output.

## Test scene

```
LLM = identity diagonal (L11=L22=L33=0x1000, off-diagonal 0)
LCM = identity diagonal
BK  = (0, 0, 0)
FC  = (0, 0, 0)
V0  = (0, 0, 0x1000)        normal facing the +Z light
V1  = (0x1000, 0, 0)        normal along +X
V2  = (0, 0x1000, 0)        normal along +Y
RGBC = (R=0x80, G=0x80, B=0x80, CODE=0)
```

Expected NCCT output for the unperturbed scene:
- `RGB0 = 0x00800000` (V0 -> blue only)
- `RGB1 = 0x00000080` (V1 -> red only)
- `RGB2 = 0x00008000` (V2 -> green only)
- `MAC = (0, 0x800, 0)` (last sub-pass, V2's color stage)

The smoke test asserts these values to catch any regression in the
expected math before the latency probes run.
