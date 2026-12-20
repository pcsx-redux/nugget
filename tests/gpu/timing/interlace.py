# Median I-line time per (bit 10, kind, height, field); field x = the field changed during the sample.
# usage: python3 interlace.py results/<log>
import sys, statistics as st
g = {}
for l in open(sys.argv[1], errors='replace'):
    f = l.split()
    if l.startswith('I control'): print(l.strip()); continue
    if len(f) == 8 and f[0] == 'I':
        b10, kind, h, f0, f1, t, b = map(int, f[1:])
        key = (b10, kind, h, f0 if f0 == f1 else 'x')
        g.setdefault(key, []).append(t - b)
for k in sorted(g, key=str):
    v = g[k]
    print('b10=%d kind=%d h=%3d field=%s n=%2d med=%6d' % (k[0], k[1], k[2], k[3], len(v), st.median(v)))
