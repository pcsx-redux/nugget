# gte-latency-cached results

SCPH-1000, SCPH-1001, SCPH-5501 and SCPH-7001, one console each, the same values on all. `N` is the smallest number of
instructions between a command and an `MTC2`/`CTC2` to the register with which the write
neither changes a result nor gets lost, with the code in the i-cache. For a register with two
halves it is the larger one; the test and its log have both. "color" and "CODE" are the two parts
of RGBC.

- The time between the command and the write is counted: every run takes `N` cycles more than the
  one with `N=0`. Neither `MTC2` nor `CTC2` waits for the command.
- `LWC2` from the scratchpad has the same `N` as `MTC2`. From RAM it is 0 to 7 less.
- A command that has to wait for an NCLIP right before it has the same `N`.
- With the i-cache flushed before each run, `N` is never larger, and up to 25 smaller.
- DPCT and NCLIP read three FIFO entries one after another, with `N` = 5, 9, 14 (DPCT), and
  0, 1, 2 (NCLIP, for each half). Which entry is RGB0 or SXY0 depends on how many values were
  stored before.
- A stall within two instructions behind the write (a load from an I/O port, or an `MFC2` that
  waits) holds the `MTC2` in the pipeline. It then goes on writing, and can win over a result that is stored later. The test
  keeps four NOPs behind the write.

## Perspective transforms

| Input register  | RTPS (15c) | RTPT (23c) |
|-----------------|-----------:|-----------:|
| VXY0 / VZ0      |        1/2 |        2/3 |
| VXY1 / VZ1      |          - |        8/9 |
| VXY2 / VZ2      |          - |      10/11 |
| RT11RT12        |          0 |          7 |
| RT13RT21        |          1 |          9 |
| RT22RT23        |          2 |         11 |
| RT31RT32        |          0 |          4 |
| RT33            |          0 |          5 |
| TRX / TRY / TRZ |      0/0/0 |      6/9/3 |
| OFX / OFY       |        5/6 |      11/12 |
| H               |          5 |         11 |
| DQA             |          9 |         17 |
| DQB             |          8 |         16 |

## Lighting (single)

| Input register  | NCS (14c) | NCCS (17c) | NCDS (19c) |
|-----------------|----------:|-----------:|-----------:|
| VXY0 / VZ0      |       1/2 |        1/2 |        1/2 |
| RGBC, color     |         - |         11 |         12 |
| RGBC, CODE      |        10 |         13 |         15 |
| IR0             |         - |          - |         13 |
| L11L12          |         0 |          0 |          0 |
| L13L21          |         0 |          0 |          0 |
| L22L23          |         0 |          0 |          0 |
| L31L32          |         1 |          1 |          1 |
| L33             |         2 |          2 |          2 |
| LR1LR2          |         4 |          4 |          4 |
| LR3LG1          |         5 |          5 |          5 |
| LG2LG3          |         6 |          6 |          6 |
| LB1LB2          |         7 |          7 |          7 |
| LB3             |         8 |          8 |          8 |
| RBK / GBK / BBK |     3/4/6 |      3/4/6 |      3/4/6 |
| RFC / GFC / BFC |         - |          - |    8/10/11 |

## Lighting (triple)

| Input register  | NCT (30c) | NCCT (39c) | NCDT (44c) |
|-----------------|----------:|-----------:|-----------:|
| VXY0 / VZ0      |       1/2 |        1/2 |        1/2 |
| VXY1 / VZ1      |       5/6 |        5/6 |        5/6 |
| VXY2 / VZ2      |     10/11 |      10/11 |      10/11 |
| RGBC, color     |         - |         33 |         37 |
| RGBC, CODE      |        26 |         35 |         40 |
| IR0             |         - |          - |         38 |
| L11L12          |         7 |          7 |          7 |
| L13L21          |         8 |          8 |          8 |
| L22L23          |         9 |          9 |          9 |
| L31L32          |        10 |         10 |         10 |
| L33             |        11 |         11 |         11 |
| LR1LR2          |        20 |         20 |         20 |
| LR3LG1          |        21 |         21 |         21 |
| LG2LG3          |        23 |         23 |         23 |
| LB1LB2          |        23 |         23 |         23 |
| LB3             |        24 |         24 |         24 |
| RBK / GBK / BBK |  19/21/22 |   19/21/22 |   19/21/22 |
| RFC / GFC / BFC |         - |          - |   33/34/36 |

## Color

| Input register  | CC (11c) | CDP (13c) |
|-----------------|---------:|----------:|
| RGBC, color     |        5 |         6 |
| RGBC, CODE      |        7 |         9 |
| IR0             |        - |         7 |
| IR1 / IR2 / IR3 |    6/7/8 |    7/9/10 |
| LR1LR2          |        0 |         0 |
| LR3LG1          |        0 |         0 |
| LG2LG3          |        0 |         0 |
| LB1LB2          |        1 |         1 |
| LB3             |        2 |         2 |
| RBK / GBK / BBK |    0/0/0 |     0/0/0 |
| RFC / GFC / BFC |        - |     2/4/5 |

## Depth-cue

| Input register  | DPCS (8c) | DPCT (17c) | DCPL (8c) | INTPL (8c) |
|-----------------|----------:|-----------:|----------:|-----------:|
| RGBC, color     |         1 |          - |         1 |          - |
| RGBC, CODE      |         4 |         13 |         4 |          4 |
| RGB0            |         - |     5/9/14 |         - |          - |
| RGB1            |         - |     5/9/14 |         - |          - |
| RGB2            |         - |     5/9/14 |         - |          - |
| IR0             |         2 |         11 |         2 |          2 |
| IR1 / IR2 / IR3 |         - |          - |     2/3/5 |      2/3/5 |
| RFC / GFC / BFC |     0/0/0 |      6/7/9 |     0/0/0 |      0/0/0 |

## Math

| Input register  | SQR (5c) | OP (6c) | NCLIP (8c) |
|-----------------|---------:|--------:|-----------:|
| IR1 / IR2 / IR3 |    0/1/2 |   1/3/2 |          - |
| RT11RT12        |        - |       0 |          - |
| RT22RT23        |        - |       0 |          - |
| RT33            |        - |       0 |          - |
| SXY0            |        - |       - |      0/1/2 |
| SXY1            |        - |       - |      0/1/2 |
| SXY2            |        - |       - |      0/1/2 |

## Misc

| Input register     | AVSZ3 (5c) | AVSZ4 (6c) | GPF (5c) | GPL (5c) |
|--------------------|-----------:|-----------:|---------:|---------:|
| SZ0                |          - |          0 |        - |        - |
| SZ1 / SZ2 / SZ3    |      0/0/0 |      0/0/0 |        - |        - |
| ZSF3 / ZSF4        |        0/- |        -/0 |        - |        - |
| RGBC, CODE         |          - |          - |        1 |        1 |
| IR0                |          - |          - |        0 |        0 |
| IR1 / IR2 / IR3    |          - |          - |    0/1/2 |    0/1/2 |
| MAC1 / MAC2 / MAC3 |          - |          - |        - |    0/1/2 |

## MVMVA

| Input register  | (RT, V0, TR) | (LL, V0, BK) | (LC, IR, BK) |
|-----------------|-------------:|-------------:|-------------:|
| VXY0 / VZ0      |          1/2 |          1/2 |            - |
| IR1 / IR2 / IR3 |            - |            - |        2/3/5 |
| Selected matrix |    0/0/0/1/2 |    0/0/0/1/2 |    0/0/0/1/2 |
| TR / BK         |        0/0/0 |        0/0/0 |        0/0/0 |

## IR1-IR3 where they are not an input

The commands keep values in them. Writes with fewer instructions change the result or are lost.

| Register        |  RTPS |    RTPT |    NCS |     NCCS |     NCDS |      NCT |     NCCT |     NCDT |
|-----------------|------:|--------:|-------:|---------:|---------:|---------:|---------:|---------:|
| IR1 / IR2 / IR3 | 7/7/2 | 15/15/8 | 8/9/11 | 12/13/14 | 13/15/16 | 24/26/27 | 34/35/36 | 38/39/41 |

## Write to use

Instructions needed between a write and a command that uses the new value. All other inputs need
none. Of the three registers of a FIFO, the largest: in DPCT one of them needs 2 and the others 0,
in NCLIP one needs 1 and the others 2.

| Command | 2 instructions | 1 instruction |
|---------|----------------|---------------|
| RTPS | VXY0, RT31RT32, TRZ | - |
| RTPT | VXY0, RT31RT32, TRZ | RT11RT12, TRX |
| NCS | VXY0, L11L12 | L13L21 |
| NCCS | VXY0, L11L12 | L13L21 |
| NCDS | VXY0, L11L12 | L13L21 |
| NCT | VXY0, L11L12 | L13L21 |
| NCCT | VXY0, L11L12 | L13L21 |
| NCDT | VXY0, L11L12 | L13L21 |
| CC | IR1, LR1LR2, RBK | IR2, LR3LG1, GBK |
| CDP | IR1, LR1LR2, RBK | IR2, LR3LG1, GBK |
| DPCS | RGBC, RFC | GFC |
| DPCT | RGB0, RGB1, RGB2, RFC | GFC |
| DCPL | RGBC, IR1, RFC | IR2, GFC |
| INTPL | IR1, RFC | IR2, GFC |
| SQR | IR1 | IR2 |
| OP | IR3, RT22RT23 | IR2, RT11RT12, RT33 |
| NCLIP | SXY0, SXY1, SXY2 | - |
| AVSZ3 | SZ1, ZSF3 | SZ2 |
| AVSZ4 | SZ1, ZSF4 | SZ2 |
| GPF | IR0, IR1 | IR2 |
| GPL | IR0, IR1, MAC1 | IR2, MAC2 |
| MVMVA(RT,V0,TR) | VXY0, RT11RT12, TRX | RT13RT21, TRY |
| MVMVA(LL,V0,BK) | VXY0, L11L12, RBK | L13L21, GBK |
| MVMVA(LC,IR,BK) | IR1, LR1LR2, RBK | IR2, LR3LG1, GBK |
