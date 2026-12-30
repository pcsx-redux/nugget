# gte-store-delay results

SCPH-1000, SCPH-1001, SCPH-5501 and SCPH-7001, identical, 3 of 3 repetitions.
N is the number of nops between the write and the use.

| arm   | N=0 | N=1 | N=2 | N=3 | N=4 |
|-------|-----|-----|-----|-----|-----|
| SQR_M | 3   | 4   | 9   | 9   | 9   |
| SQR_L | 3   | 4   | 9   | 9   | 9   |
| OP_C  | 5   | 5   | 7   | 7   | 7   |
| RD_M  | 2   | 2   | 3   | 3   | 3   |
| RD_C  | 5   | 5   | 7   | 7   | 7   |
| SW_M  | 2   | 2   | 3   | 3   | 3   |

In these arms a use with two or more instructions between it and the mtc2,
ctc2 or lwc2 sees the new value, and with one it sees the old one. The uses
are SQR reading IR1, OP reading RT22, mfc2, cfc2 and swc2. What other command
inputs need depends on the command and the register, see
[write-to-use](../write-to-use/RESULTS.md). With N=0, IR1 reads back after SQR as the
written 3 rather than either square (MAC1 was not read).
