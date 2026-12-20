#!/usr/bin/env python3
"""Fit the gpu-timing gap arms (Q, V, S, Y, O lines) from one serial log.

usage: python3 fit.py serial.log  (results/ holds the logs behind the drawing-timings figures)
Q: net = med - base fitted as setup + rows*per_row + pixels*per_pixel over the
eight shapes of each class; residuals printed per shape (in the order logged).
Y: copies fitted the same way per (mode) group, plus raw nets.
All figures are CPU cycles.
"""
import sys


def lsq(X, y):
    n = len(X[0])
    A = [[sum(r[i] * r[j] for r in X) for j in range(n)] for i in range(n)]
    B = [sum(r[i] * v for r, v in zip(X, y)) for i in range(n)]
    for i in range(n):
        p = max(range(i, n), key=lambda k: abs(A[k][i]))
        A[i], A[p] = A[p], A[i]
        B[i], B[p] = B[p], B[i]
        if abs(A[i][i]) < 1e-12:
            return None
        for k in range(i + 1, n):
            f = A[k][i] / A[i][i]
            for j in range(i, n):
                A[k][j] -= f * A[i][j]
            B[k] -= f * B[i]
    x = [0.0] * n
    for i in reversed(range(n)):
        x[i] = (B[i] - sum(A[i][j] * x[j] for j in range(i + 1, n))) / A[i][i]
    return x


def tri_px(w, h):
    tot = 0
    for y in range(h):
        xe = w * (h - y) / h
        tot += int(-(-xe // 1)) if xe != int(xe) else int(xe)
    return tot


def fit(pts):
    c = lsq([(1, r, p) for r, p, _ in pts], [v for _, _, v in pts])
    res = [round(v - (c[0] + c[1] * r + c[2] * p)) for r, p, v in pts]
    return c, res


KIND = {0: 'tri', 1: 'quad', 2: 'rect'}


def main():
    q, v, s, y, o, other = {}, [], [], [], [], []
    for line in open(sys.argv[1], errors='replace'):
        f = line.split()
        if not f:
            continue
        if f[0] in ('REV', 'SUMMARY') or line.startswith('O control') or line.startswith('Q masked'):
            other.append(line.strip())
        elif f[0] == 'Q' and len(f) == 15:
            kind, g, tex, semi, win, cold, raw, mask, w, h, mn, med, mx, base = map(int, f[1:])
            px = tri_px(w, h) if kind == 0 else w * h
            q.setdefault((kind, g, tex, semi, win, cold, raw, mask), []).append((h, px, med - base, mx - mn))
        elif f[0] == 'V' and len(f) == 12:
            v.append(list(map(int, f[1:])))
        elif f[0] == 'S' and len(f) == 12:
            s.append(list(map(int, f[1:])))
        elif f[0] == 'Y' and len(f) == 11:
            y.append(list(map(int, f[1:])))
        elif f[0] == 'O':
            o.append(line.strip())
    for l in other:
        print(l)
    print('# Q kind g tex semi win cold raw mask: setup per_row per_pixel | spread | residuals')
    for k, pts in q.items():
        c, res = fit([(r, p, n) for r, p, n, _ in pts])
        kind, g, tex, semi, win, cold, raw, mask = k
        print('Q %-4s g%d tex%-2d semi%d win%d cold%d raw%d mask%d: %6.0f %6.2f %6.3f | %4d | %s' % (
            KIND[kind], g, tex, semi, win, cold, raw, mask, c[0], c[1], c[2], max(sp for *_, sp in pts), res))
    print('# V tex semi win cold fixed w h net per_row(net/h)')
    for tex, semi, win, cold, fixed, w, h, mn, med, mx, base in v:
        n = med - base
        print('V %2d %d %d %d %d %3d %3d %6d %7.2f  spread %d' % (tex, semi, win, cold, fixed, w, h, n, n / h, mx - mn))
    print('# S tex u v w h first second(min/med/max) third base -> net first second third')
    for tex, u, vv, w, h, a, bmn, bmed, bmx, c3, base in s:
        print('S %2d %3d %3d %3d %3d  first %6d second %6d [%d..%d] third %6d  per_px first %.3f second %.3f' % (
            tex, u, vv, w, h, a - base, bmed - base, bmn - base, bmx - base, c3 - base,
            (a - base) / (w * h), (bmed - base) / (w * h)))
    print('# Y sx sy dx dy w h net')
    for sx, sy, dx, dy, w, h, mn, med, mx, base in y:
        print('Y %3d %3d %3d %3d %3d %3d %7d  spread %d' % (sx, sy, dx, dy, w, h, med - base, mx - mn))
    # copy fit on the eight-shape set (dst 0,256, src 0,0)
    shp = {(240, 16), (120, 32), (64, 60), (32, 120), (16, 240), (240, 64), (120, 128), (64, 240)}
    first = {}
    for sx, sy, dx, dy, w, h, mn, med, mx, base in y:
        if (sx, sy, dx, dy) == (0, 0, 0, 256) and (w, h) in shp:
            first.setdefault((w, h), (h, w * h, med - base))
    pts = list(first.values())
    if len(pts) > 3:
        c, res = fit(pts)
        print('Y fit eight shapes: %6.0f %6.2f %6.3f | %s' % (c[0], c[1], c[2], res))
    # page-open model: setup + opens*per_open + pixels*per_px, opens = h*ceil(w/128)
    pts = [(h * -(-w // 128), w * h, med - base) for sx, sy, dx, dy, w, h, mn, med, mx, base in y
           if (sx, sy, dx, dy) == (0, 0, 0, 256)]
    if len(pts) > 3:
        c, res = fit(pts)
        print('Y fit page model (opens=h*ceil(w/128)) all dst(0,256) points: %6.0f %6.2f/open %6.3f/px | max|res| %d' % (
            c[0], c[1], c[2], max(abs(r) for r in res)))
    for l in o:
        print(l)


main()
