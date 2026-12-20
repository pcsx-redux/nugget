# Fit the L2 lines (leftClipArm): net = a + s*n per (side, kind); s in cycles per
# clipped pixel for the whole 128-row primitive, s/128 per clipped pixel per row.
# usage: python3 clipfit.py results/<log>
import sys
d = {}
for l in open(sys.argv[1], errors='replace'):
    f = l.split()
    if len(f) == 9 and f[0] == 'L2':
        side, kind, n, mn, med, mx, base, bad = map(int, f[1:])
        d.setdefault((side, kind), []).append((n, med - base, mx - mn, bad))
K = {0: 'flat rect', 1: 'tex15 rect', 2: 'gouraud quad', 3: 'tex15 quad'}
for (side, kind), p in sorted(d.items()):
    xs = [n for n, *_ in p]; ys = [v for _, v, *_ in p]; m = len(p)
    mx_, my = sum(xs) / m, sum(ys) / m
    sxx = sum((x - mx_) ** 2 for x in xs)
    s = sum((x - mx_) * (y - my) for x, y in zip(xs, ys)) / sxx
    a = my - s * mx_
    res = [y - (a + s * x) for x, y in zip(xs, ys)]
    se = (sum(r * r for r in res) / (m - 2) / sxx) ** 0.5
    print('%s %-12s a=%7.0f slope=%.4f +- %.4f /clipped px (%.5f per px per row) bad=%s' % (
        'left ' if side == 0 else 'right', K[kind], a, s, se, s / 128, sorted({b for *_, b in p})))
    print('     n:net ' + ' '.join('%d:%d' % (n, v) for n, v, *_ in p))
