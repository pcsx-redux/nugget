#!/usr/bin/env python3
"""Fit cold - cached = c + k * misses for the N lines (mappedArm) of a log.
usage: python3 missfit.py results/<log>
misses come from a cache model: blocks 4bpp 64x64 (entry 16 texels), 8bpp 64x32
(entry 8), 15bpp 32x32 (entry 4), 256 entries, one tag each; the quad is drawn
as triangle (v0,v1,v2) then (v1,v2,v3), rows top-down, pixels left to right,
texel = the affine UV at the pixel rounded half up (the sampler's +0x8000 bias,
see tests/gpu/raster/affine/raster-expected-phase17.h)."""
import math
import sys

GEOM = {4: (64, 64, 16), 8: (64, 32, 8), 15: (32, 32, 4)}


def uvs(mode, w, h):
    out = []
    for k in range(4):
        x, y = (w if k & 1 else 0), (h if k & 2 else 0)
        if mode == 1: u, v = 2 * x, 2 * y
        elif mode == 2: u, v = x // 2, y // 2
        elif mode == 3:
            dx, dy = x - w // 2, y - h // 2
            u = 128 + int((dx - dy) * 181 / 256); v = 128 + int((dx + dy) * 181 / 256)
        else: u, v = x, y
        out.append((min(max(u, 0), 255), min(max(v, 0), 255)))
    return out


def misses(tex, mode, w, h):
    (u0, v0), (u1, _), (u2, v2), _ = [(a, b) for a, b in uvs(mode, w, h)]
    U = uvs(mode, w, h)
    dux, dvx = (U[1][0] - U[0][0]) / w, (U[1][1] - U[0][1]) / w
    duy, dvy = (U[2][0] - U[0][0]) / h, (U[2][1] - U[0][1]) / h
    bw, bh, ew = GEOM[tex]
    per = bw // ew
    cache = {}
    m = px = 0
    for tri in (0, 1):
        for y in range(h):
            for x in range(w):
                if (x / w + y / h < 1) != (tri == 0):
                    continue
                u = math.floor(U[0][0] + dux * x + duy * y + 0.5) & 255
                v = math.floor(U[0][1] + dvx * x + dvy * y + 0.5) & 255
                idx = (v % bh) * per + (u % bw) // ew
                tag = (u // bw, v // bh)
                if cache.get(idx) != tag:
                    m += 1
                    cache[idx] = tag
                px += 1
    return m, px


def lsq2(pts):
    n = len(pts); sx = sum(p[0] for p in pts); sy = sum(p[1] for p in pts)
    sxx = sum(p[0] ** 2 for p in pts); sxy = sum(p[0] * p[1] for p in pts)
    k = (n * sxy - sx * sy) / (n * sxx - sx * sx); c = (sy - k * sx) / n
    return c, k


d = {}
for line in open(sys.argv[1], errors='replace'):
    f = line.split()
    if len(f) == 11 and f[0] == 'N':
        tex, semi, mode, win, w, h, mn, med, mx, base = map(int, f[1:])
        d[(tex, semi, mode, w, win)] = med - base
for tex in (4, 8, 15):
    for semi in (0, 1):
        pts = []
        for mode in range(4):
            for w in sorted({k[3] for k in d if k[:3] == (tex, semi, mode)}):
                if (tex, semi, mode, w, 0) in d and (tex, semi, mode, w, 1) in d:
                    m, px = misses(tex, mode, w, w)
                    pts.append((m, d[(tex, semi, mode, w, 0)] - d[(tex, semi, mode, w, 1)], mode, w, px))
        if len(pts) < 3:
            continue
        c, k = lsq2([(m, dd) for m, dd, *_ in pts])
        res = [dd - (c + k * m) for m, dd, *_ in pts]
        rms = (sum(r * r for r in res) / len(res)) ** 0.5
        eff = {}
        for m, dd, mode, w, px in pts:
            eff[mode] = (w, dd / m)
        print('tex%-2d semi%d: c=%6.0f k=%6.2f/miss rms=%5.0f max|res|=%5.0f | largest size per mode, (cold-cached)/misses: %s' % (
            tex, semi, c, k, rms, max(abs(r) for r in res), ' '.join('m%d:%.1f' % (md, e[1]) for md, e in sorted(eff.items()))))
        for (m, dd, mode, w, px), r in zip(pts, res):
            print('   mode%d %3dx%-3d px=%5d misses=%5d cold-cached=%6d res=%5.0f' % (mode, w, w, px, m, dd, r))
