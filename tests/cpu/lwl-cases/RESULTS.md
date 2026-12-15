# lwl-cases results

SCPH-1001 (two runs), SCPH-5501 and SCPH-7001 print the same 48 lines, and RAM
and the scratchpad agree. Every LWL/LWR/SWL/SWR case moves the bytes the
little-endian MIPS-I definition says, with rt starting at AABBCCDDh and the
word at 44332211h:

| k | lwl | lwr | swl | swr |
|---|---|---|---|---|
| 0 | 11BBCCDD | 44332211 | 443322AA | AABBCCDD |
| 1 | 2211CCDD | AA443322 | 4433AABB | BBCCDD11 |
| 2 | 332211DD | AABB4433 | 44AABBCC | CCDD2211 |
| 3 | 44332211 | AABBCC44 | AABBCCDD | DD332211 |

A lone lwr at k=0 or lwl at k=3 loads the whole word, and swr at k=0 or swl
at k=3 stores it, with no exception. The pair lwl 3+k / lwr k gives the
unaligned word in either order with no slot between them (k=1: 55443322), and
reading rt in the slot right after the second load returns AABBCCDD, the value
from before both. A lwl or lwr right after a lw of the same register merges
into the word the lw loads (lw 0F1E2D3C then lwl k=1: 22112D3C).
