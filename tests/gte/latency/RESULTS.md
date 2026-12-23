# GTE input-register latency table (SCPH-5501)

**Do not use these numbers as safe distances.** They are what the straight code
of `tests/gte/latency*` measures, and most of them are too small. The numbers for
code that runs from the i-cache are in
[../latency-cached/RESULTS.md](../latency-cached/RESULTS.md).

For each (instruction, input register), the tables have the smallest `N` for which
an `MTC2`/`CTC2` to that register `N` nops after the GTE op did not change the
output, in one build on one SCPH-5501. Method: [README.md](README.md).

## Why they are too small

- The two sweeps of a test are far larger than the 4 KiB i-cache, so the first one
  warms nothing up. Line fills fall between the command and the write. They hold
  the write back while the command goes on.
- How many line fills there are depends on the place of the code in the cache
  line. The same source moved by 8 bytes changes 32 of 77 cells, by up to 3.
- In the scenes of the triple commands and of RTPS, RTPT, CC and CDP many matrix
  elements and vertex components are zero. A register that is multiplied by zero
  reads as `N=0`, although the command still reads it later.
- The CODE byte of RGBC is zero in both the scene and the canary, so its read,
  which comes after the one of the color, is not seen.

## Perspective transforms

| Input register | RTPS (15c) | RTPT (23c) |
|----------------|-----------:|-----------:|
| VXY0 / VZ0     |       0/0  |       0/0  |
| VXY1 / VZ1     |        -   |       3/0  |
| VXY2 / VZ2     |        -   |       2/0  |
| R11R12         |          0 |          2 |
| R13R21         |          0 |          4 |
| R22R23         |          0 |          4 |
| R31R32         |          0 |          0 |
| R33            |          0 |          0 |
| TRX / TRY / TRZ|     0/0/0  |     1/4/1  |
| OFX / OFY      |       1/0  |       5/4  |
| H              |          1 |          5 |
| DQA            |          4 |          7 |
| DQB            |          3 |          6 |

## Lighting (single)

NCS, NCCS, NCDS - test scene uses non-axis-aligned V0 = (0x600, 0x800,
0xA00) so every L matrix entry contributes.

| Input register | NCS (14c) | NCCS (17c) | NCDS (19c) |
|----------------|----------:|-----------:|-----------:|
| VXY0 / VZ0     |      0/0  |       0/1  |       0/1  |
| RGBC           |       -   |          3 |          3 |
| L11L12..L31L32 |          0 |          0 |          0 |
| L33            |          0 |          0 |          0 |
| LR1LR2         |          2 |          2 |          2 |
| LR3LG1         |          1 |          1 |          1 |
| LG2LG3         |          1 |          1 |          1 |
| LB1LB2         |          2 |          2 |          2 |
| LB3            |          3 |          3 |          3 |
| RBK / GBK / BBK|     0/2/1  |       0/2/1|       0/2/1|
| RFC / GFC / BFC|       -    |       -    |     2/3/4  |

## Lighting (triple)

NCT, NCCT, NCDT.

| Input register | NCT (30c) | NCCT (39c) | NCDT (44c) |
|----------------|----------:|-----------:|-----------:|
| VXY0 / VZ0     |      0/2  |       0/2  |       0/0  |
| VXY1 / VZ1     |      0/1  |       0/1  |       0/1  |
| VXY2 / VZ2     |      1/3  |       3/3  |       3/4  |
| RGBC           |       -   |         12 |         15 |
| L11L12         |          0 |          1 |          1 |
| L13L21         |          0 |          0 |          0 |
| L22L23         |          3 |          3 |          3 |
| L31L32         |          0 |          1 |          2 |
| L33            |          0 |          1 |          2 |
| LR1LR2         |          6 |          5 |          5 |
| LR3LG1         |          3 |          3 |          4 |
| LG2LG3         |          8 |          8 |          7 |
| LB1LB2         |          8 |          7 |          7 |
| LB3            |          6 |          5 |          5 |
| RBK / GBK / BBK|     8/9/9  |     9/6/9  |     7/7/7  |
| RFC / GFC / BFC|       -    |       -    |    13/14/14|

## Color

CC and CDP use only IR / LCM / BK / RGBC (and FC for CDP).

| Input register | CC (11c) | CDP (13c) |
|----------------|---------:|----------:|
| RGBC           |        0 |         1 |
| IR0            |       -  |         2 |
| IR1 / IR2 / IR3|   1/2/2  |     2/3/2 |
| LR1LR2         |        0 |         0 |
| LR3LG1         |        0 |         0 |
| LG2LG3         |        0 |         0 |
| LB1LB2         |        1 |         1 |
| LB3            |        0 |         0 |
| RBK / GBK / BBK|   0/0/0  |     0/0/0 |
| RFC / GFC / BFC|     -    |     0/2/0 |

## Depth-cue

DPCS (8c), DPCT (17c), DCPL (8c), INTPL (8c).

| Input register | DPCS | DPCT | DCPL | INTPL |
|----------------|-----:|-----:|-----:|------:|
| RGBC           |    0 |   -  |    0 |    -  |
| RGB0           |   -  |    4 |   -  |    -  |
| RGB1           |   -  |    4 |   -  |    -  |
| RGB2           |   -  |    0 |   -  |    -  |
| IR0            |    1 |    4 |    0 |     1 |
| IR1 / IR2 / IR3|   -  |   -  | 1/0/1|  0/1/0|
| RFC / GFC / BFC|0/0/0 |1/2/3 |0/0/0 | 0/0/0 |

## Math

SQR (5c), OP (6c), NCLIP (8c).

| Input register | SQR | OP | NCLIP |
|----------------|----:|---:|------:|
| IR1 / IR2 / IR3| 0/0/1 | 0/1/0 |   -  |
| R11R12         |   - |  0 |   -  |
| R22R23         |   - |  0 |   -  |
| R33            |   - |  0 |   -  |
| SXY0           |   - |  - |    0 |
| SXY1           |   - |  - |    1 |
| SXY2           |   - |  - |    1 |

## Misc

AVSZ3 (5c), AVSZ4 (6c), GPF (5c), GPL (5c) - all simple 5-6 cycle ops.

| Input register | AVSZ3 | AVSZ4 | GPF | GPL |
|----------------|------:|------:|----:|----:|
| SZ0            |    -  |     0 |  -  |  -  |
| SZ1 / SZ2 / SZ3|  0/0/0|  0/0/0|  -  |  -  |
| ZSF3 / ZSF4    | 0 / - | - / 0 |  -  |  -  |
| IR0            |    -  |    -  |   0 |   0 |
| IR1 / IR2 / IR3|    -  |    -  |0/0/0|0/0/0|
| MAC1/2/3       |    -  |    -  |  -  |0/0/0|

## MVMVA

MVMVA is parameterized over (mx, v, cv). 8 cycles regardless of
parameter selection. Three documented variants probed:

| Input register | (RT, V0, TR) | (LL, V0, BK) | (LC, IR, BK) |
|----------------|-------------:|-------------:|-------------:|
| VXY0 / VZ0     |        0/0   |       0/2    |        -     |
| IR1 / IR2 / IR3|        -     |       -      |     1/0/1    |
| Matrix entries |        all 0 |    0/0/0/1/1 |      mostly 0|
| TR / BK        |   0/0/0      |    0/0/0     |     0/0/0    |
