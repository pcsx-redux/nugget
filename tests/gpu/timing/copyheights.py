# Per-width fit of the copyHeightArm points (the last 32 Y lines): net = setup + h*per_row.
# usage: python3 copyheights.py results/<log>
import sys
# per width: fit net = a + b*h over the copyHeightArm points (dst 0,256, heights 1..128)
pts = {}
seen = set()
lines = [l.split() for l in open(sys.argv[1], errors='replace') if l.startswith('Y ')]
# copyHeightArm is the last block of Y lines with w in 128..512 step 128 and h in its list
for f in lines[-32:]:
    sx, sy, dx, dy, w, h, mn, med, mx, base = map(int, f[1:])
    pts.setdefault(w, []).append((h, med - base))
for w, p in sorted(pts.items()):
    n = len(p); sx = sum(h for h, _ in p); sy = sum(v for _, v in p)
    sxx = sum(h * h for h, _ in p); sxy = sum(h * v for h, v in p)
    b = (n * sxy - sx * sy) / (n * sxx - sx * sx); a = (sy - b * sx) / n
    res = [round(v - (a + b * h)) for h, v in p]
    print('w=%3d setup=%5.0f per_row=%7.1f  per_row-1.25*w=%6.1f  raw=%s res=%s' % (w, a, b, b - 1.25 * w, [v for _, v in p], res))
