# Math routines

This directory contains small math routines written for the R3000A. Include `math.h` and link the matching source file.

`isqrt.s` provides `int isqrt(uint32_t n)`, which returns $\lfloor\sqrt{n}\rfloor$ for every 32-bit input. It uses the GTE's LZCS/LZCR leading-zero counter, so the GTE must be enabled before calling it. The routine is a table lookup plus at most one multiplication for the estimate and, for about 11% of inputs, one more to check it. There are no loops and no divisions.

The first part of this document explains why it works. The second part derives the guarantees the code relies on.

## How it works

### Square root turns multiplying into halving

The routine is built on one identity: multiplying the input by $4$ multiplies its square root by $2$. More generally, shifting $n$ left by $2k$ bits multiplies $\sqrt{n}$ by $2^k$, which a right shift by $k$ bits undoes:

$$\sqrt{n \cdot 2^{2k}} = \sqrt{n} \cdot 2^k$$

The shift has to be even. Shifting $n$ left by an odd number of bits would multiply the root by a power of $\sqrt{2}$, and there is no way to undo that with a shift: you cannot shift by half a bit.

So the routine does not need to handle the full 32-bit range directly. It can move any input up into one fixed range, take the square root there, and move the answer back down. The table at the heart of the routine only sees inputs in that range and does not need to know how large the original input was.

### Normalising the input

The fixed range is $[2^{30}, 2^{32})$, that is, values whose top set bit is bit 30 or bit 31. Two bits are needed because the shift must be even: a value whose top bit is bit 30 after an even shift cannot be pushed one more bit up.

- If $n \ge 2^{30}$, it is already in range and no shift is needed.
- Otherwise, the GTE leading-zero counter gives the number of leading zeros of $n$. Clearing its lowest bit rounds it down to an even number $2k$, and $m = n \ll 2k$ is in range.

For example, $n = 1000$ has 22 leading zeros, so $k = 11$ and $m = 1000 \cdot 2^{22} = 4194304000$. Its root is $\sqrt{1000} \cdot 2^{11} \approx 64763.4$, and shifting that right by 11 gives 31, which is $\lfloor\sqrt{1000}\rfloor$.

Inputs of $2^{30}$ and above skip the GTE entirely. This saves time on the path that needs no shift, and also stays clear of the fact that the counter counts leading ones when bit 31 is set.

### The table

Over $[2^{30}, 2^{32})$, the square root runs from $32768$ to just under $65536$, and the curve is smooth enough that a straight line is a good fit over short stretches. The range is cut into 384 segments of $2^{23}$ each, and each segment gets one 32-bit table word holding a straight-line approximation of the root over that segment.

The top 9 bits of $m$ pick the segment. The next 11 bits, $b$, say how far into the segment $m$ is. The word holds both the line's starting value and its slope: the slope $d$ lives in the word's low 12 bits, and the estimate is

$$E = w + d \cdot b$$

where $w$ is the whole word. $E$ is a fixed-point number with 16 integer bits and 16 fractional bits: $E / 2^{16} \approx \sqrt{m}$. Shifting $E$ right by $16 + k$ removes the fraction and undoes the normalisation in a single shift.

Storing the slope in the low bits of the starting value means one load fetches everything the estimate needs. The price is a little accuracy: the starting value can only be chosen in steps of $2^{12}$.

### Small inputs

Inputs below 256 skip all of the above: a 256-byte table holds $\lfloor\sqrt{n}\rfloor$ for each of them, so the answer is a single byte load. This is also the path for $n = 0$, which the leading-zero path could not handle, since a count of 32 would request a shift MIPS cannot express.

### Fixing the last bit

The estimate is not exact. It is built so that it is never too small to give the right answer, but it can be slightly too large, and when the true root sits just below a whole number, the truncated estimate can come out one too high.

That can only happen when the fractional part of $E$ (the bits the final shift throws away) is small, because the estimate is never far above the true root. The routine compares that fractional part against $3d$, three times the segment's slope. If the fraction is at least $3d$, the truncated estimate is guaranteed correct and the routine returns it. Otherwise it squares the candidate, compares the square against $n$, and subtracts one if the square is too large.

So the cost is one multiplication for the estimate, and a second one only when the estimate falls close enough to a whole number to be in doubt. Over all 32-bit inputs, that is about 11% of them.

## The details

### Notation

For an input $n \ge 256$, let $k$ be the half-shift ($k = 0$ for $n \ge 2^{30}$), and $m = n \cdot 2^{2k} \in [2^{30}, 2^{32})$. Write

$$m = i \cdot 2^{23} + b \cdot 2^{12} + c, \qquad 128 \le i < 512,\quad 0 \le b < 2048,\quad 0 \le c < 2^{12}$$

The table word for segment $i$ is $w_i$, its slope is $d_i = w_i \bmod 2^{12}$, and the estimate is $E = w_i + d_i b$. The low bits $c$ are ignored, so every $m$ in the same cell (same $i$ and $b$) gets the same $E$. Let $m_0 = i \cdot 2^{23} + b \cdot 2^{12}$ be the lowest value of the cell.

The quantity $E$ estimates is

$$S(m) = 2^{16}\sqrt{m}$$

and the answer is $r = \lfloor\sqrt{n}\rfloor = \lfloor S(m) / U\rfloor$ with $U = 2^{16+k}$, since $S(m) = 2^{16+k}\sqrt{n}$. The routine computes $q = \lfloor E / U \rfloor$ and the fraction $f = E \bmod U$.

### The table's properties

The correctness argument needs four properties of the 384 words. None of them follows from the shape of the code; they are properties of the table's contents, and any replacement table must satisfy them.

1. **No overflow.** $E < 2^{32}$ for every cell. This keeps $E$ exact in a register, and bounds $q \le 65535$, so $q^2$ fits in 32 bits.
2. **Never below the cell's lowest root.** $E \ge \lceil S(m_0) \rceil$ for every cell.
3. **Never below a whole root.** For every perfect square $n = j^2 \ge 256$, normalised the same way, $E \ge j \cdot 2^{16+k}$.
4. **Bounded overshoot.** $E - S(m_0) < 3d_i$ for every cell.

Properties 2 and 3 are distinct: a square can sit in the middle of a cell, where $S$ is already larger than $S(m_0)$.

### Why the estimate is never too small

We need $q \ge r$, that is, $E \ge rU$. The square $r^2 \cdot 2^{2k}$ is at most $m$, and it lies either in the same cell as $m$ or in an earlier one.

- If $r^2 \cdot 2^{2k} \le m_0$, then $rU = S(r^2 \cdot 2^{2k}) \le S(m_0)$, and since $rU$ is a whole number it is at most $\lceil S(m_0) \rceil \le E$ by property 2.
- Otherwise $m_0 < r^2 \cdot 2^{2k} \le m$, so the square is in the same cell as $m$ and gets the same $E$. The square itself is a valid input ($r \ge 16$ because $n \ge 256$) with the same $k$, and property 3 gives $E \ge rU$.

### Why the estimate is at most one too large

Since $S(m) \ge S(m_0)$, property 4 gives $E - S(m) < 3d_i$ for every $m$ in the cell. The slope is a 12-bit field, so $3d_i < 3 \cdot 2^{12} < 2^{16} \le U$. The estimate is therefore less than one step of $U$ above $S(m)$, and $q$ is either $r$ or $r + 1$.

When $q = r + 1$, the boundary $B = (r + 1)U$ lies between the true value and the estimate: $S(m) < B \le E$. Then

$$f = E - B < E - S(m) < 3d_i$$

Contrapositively, $f \ge 3d_i$ implies $q = r$, and the routine can return $q$ directly. When $f < 3d_i$, $q$ is $r$ or $r + 1$, and $r + 1$ is exactly the case $q^2 > n$, so

$$r = q - [q^2 > n]$$

which is the single multiplication, `sltu`, and `subu` at the end of the routine.

The window is $3d_i$ because the table's overshoot reaches about $2.87\,d_i$, and $3d_i$ is cheap: `sll` by one and an `addu`, overlapping the estimate's own multiplication.

### Where the overshoot comes from

Property 4 is checked by the script at the end of this document. Its size is easy to estimate. In units of the slope $d_i$, which is how far $S$ moves across one cell:

- A straight line through two points of the concave square root curve sags below it in between. Over a segment of width $h = 2^{23}$, the sag is at most $\frac{h^2}{8}\,|S''|$, which works out to about $\frac{2^{30}}{m}\,d_i$: about one $d_i$ at the bottom of the range, a quarter at the top. A line that stays above the curve has to be lifted by about that much, and near the segment ends the lift shows up as overshoot.
- The starting value's low 12 bits are taken by the slope, so it can only be chosen in steps of $2^{12}$. Rounding it up adds up to $4095$, which is roughly one to two $d_i$ since the slope runs from about $2^{11}$ at the top of the range to about $2^{12}$ at the bottom.
- The slope is a whole number, so the line cannot follow the ideal one exactly, and any difference grows across the 2048 cells of a segment.

These add up to a few $d_i$, and the table keeps the total under $3d_i$.

### Comparing the fraction without masking it

For $n \ge 2^{30}$, $k = 0$ and the fraction is just the low 16 bits of $E$, compared against $3d_i$ directly.

For the shifted path the fraction is the low $16 + k$ bits of $E$, a variable-width field. The code shifts both $E$ and $3d_i$ left by $16 - k$: that pushes the discarded fraction to the top of the register and drops everything above it, and the unsigned comparison of the two shifted values is the same as comparing $f$ against $3d_i$. Here $1 \le k \le 11$, so $3d_i \ll (16-k)$ stays below $2^{29}$ and nothing is lost.

The shift amount is free: MIPS variable shifts use only the low 5 bits of the amount, so negating $16 + k$ (already computed for the final right shift) gives a left shift of $32 - (16 + k) = 16 - k$.

### Layout

Everything is addressed from one base, loaded with a single `lui`:

| Offset from base | Contents |
|---|---|
| 0 to 255 | byte table for $n < 256$ |
| 256 to 511 | the code, padded to offset 512 |
| 512 to 2047 | 384 table words |

The segment index $i = m \gg 23$ is always between 128 and 511, because $m \ge 2^{30}$. The code computes the word's byte offset as `(m >> 21) & 0x7fc`, which is $4i$, and adds the base. The first word anyone reads is at $4 \cdot 128 = 512$, which is where the table starts, so no subtraction of 128 is needed. Offsets below 512 would belong to entries 0 to 127, which no normalised input can reach, and that space holds the byte table and the code instead.

The byte table is indexed the same way, base plus $n$, so both lookups share the base register.

### Re-checking the table

This Python script checks the four properties against the words in `isqrt.s`. Run it from this directory after changing the table.

```python
import re
from math import isqrt

words = [int(x, 16) for x in re.findall(r"\.word\s+0x([0-9a-f]+)", open("isqrt.s").read())]
assert len(words) == 384

def estimate(m):
    w = words[(m >> 23) - 128]
    d = w & 0xFFF
    return w + d * ((m >> 12) & 0x7FF), d

for i in range(128, 512):
    for b in range(2048):
        m0 = (i << 23) | (b << 12)
        e, d = estimate(m0)
        r = isqrt(m0 << 32)                              # floor of S(m0)
        assert e < 1 << 32                               # property 1
        assert e >= r + (r * r != m0 << 32)              # property 2
        assert e < 3 * d or (e - 3 * d) ** 2 < m0 << 32  # property 4

for j in range(16, 65536):                               # property 3
    s = (32 - (j * j).bit_length()) & ~1                 # same shift as the routine
    e, d = estimate(j * j << s)
    assert e >= j << (16 + s // 2)
print("ok")
```
