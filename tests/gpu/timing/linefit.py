# Fit L3 (clipped lines) and A2 (drawing-area window swept) lines: net = a + s*n.
# usage: python3 linefit.py results/<log>
import sys


def fit(p):
    xs = [x for x, _ in p]; ys = [y for _, y in p]; m = len(p)
    mx, my = sum(xs) / m, sum(ys) / m
    sxx = sum((x - mx) ** 2 for x in xs)
    s = sum((x - mx) * (y - my) for x, y in p) / sxx
    a = my - s * mx
    res = [y - (a + s * x) for x, y in p]
    se = (sum(r * r for r in res) / max(m - 2, 1) / sxx) ** 0.5
    return a, s, se


L, A = {}, {}
for l in open(sys.argv[1], errors='replace'):
    f = l.split()
    if len(f) == 10 and f[0] == 'L3':
        o, e, od, g, n, mn, med, mx, base = map(int, f[1:])
        L.setdefault((o, e, od, g), []).append((n, med - base))
    if len(f) == 7 and f[0] == 'A2':
        k, cx, mn, med, mx, base = map(int, f[1:])
        A.setdefault(k, []).append((cx, med - base))
ON = ['horiz', 'vert', '45deg', 'x-major', 'y-major', 'polyline']
for k, p in sorted(L.items()):
    a, s, se = fit(p)
    print('L3 %-8s clipped-at-%s %s g%d: a=%6.0f slope=%.4f +- %.4f /clipped px | %s' % (
        ON[k[0]], 'first' if k[1] == 0 else 'second', 'swapped' if k[2] else 'as-is  ', k[3], a, s, se,
        ' '.join('%d:%d' % q for q in p)))
AN = ['flat rect', 'tex15 rect', 'gour quad', 'tex15 quad', 'flat tri', 'gour tri', 'tex15 tri']
for k, p in sorted(A.items()):
    a, s, se = fit(p)
    a4, s4, se4 = fit([q for q in p if q[0] % 4 == 0])
    print('A2 %-10s slope=%.4f +- %.4f per window px (cx%%4==0 only: %.4f +- %.4f) | %s' % (
        AN[k], s, se, s4, se4, ' '.join('%d:%d' % q for q in p)))
T = {}
for l in open(sys.argv[1], errors='replace'):
    f = l.split()
    if len(f) == 10 and f[0] == 'L4':
        sl, dr, ex, od, n, mn, med, mx, base = map(int, f[1:])
        T.setdefault((sl, dr, ex, od), []).append((n, med - base))
SN = ['45deg', '2:1', '1:2']
for k, p in sorted(T.items()):
    a, s, se = fit(p)
    print('L4 %-5s %s exit=%-6s %s: a=%6.0f slope=%.4f +- %.4f /tail px | %s' % (
        SN[k[0]], 'down-right' if k[1] == 0 else 'up-right  ', 'right' if k[2] == 0 else ('bottom' if k[1] == 0 else 'top'),
        'A-first' if k[3] == 0 else 'B-first', a, s, se, ' '.join('%d:%d' % q for q in p)))
