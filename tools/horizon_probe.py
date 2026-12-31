"""Print the procedural horizon-ring height at candidate landmark angles.

Mirrors the ring formula in src/meshlet.cpp (Step 7 horizon skirt). rimH is the terrain
height at the map boundary minus 0.35; pass it with --rim.
"""
import argparse
import math

HALF = 96.0
OUTER = 2500.0
ROWS = 14
SEGS = 96


def hash2(x, y):
    h = math.sin(x * 127.1 + y * 311.7) * 43758.5453
    return h - math.floor(h)


def vnoise(x, y):
    xi = math.floor(x)
    yi = math.floor(y)
    fx = x - xi
    fy = y - yi
    fx = fx * fx * (3.0 - 2.0 * fx)
    fy = fy * fy * (3.0 - 2.0 * fy)
    a = hash2(xi, yi)
    b = hash2(xi + 1, yi)
    c = hash2(xi, yi + 1)
    d = hash2(xi + 1, yi + 1)
    return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy


def fbm(x, y):
    total = 0.0
    amp = 0.5
    freq = 1.0
    for _ in range(4):
        total += amp * vnoise(x * freq, y * freq)
        freq *= 2.07
        amp *= 0.5
    return total


def ring_point(i, k, rim_h):
    dx = math.cos(i / SEGS * 2.0 * math.pi)
    dz = math.sin(i / SEGS * 2.0 * math.pi)
    edge = HALF / max(abs(dx), abs(dz))
    t = k / (ROWS - 1)
    rt = t ** 1.55
    r = HALF + (OUTER - HALF) * rt
    inner = 1.0 - t ** 0.55
    px = dx * r * (1.0 - inner) + dx * edge * inner
    pz = dz * r * (1.0 - inner) + dz * edge * inner
    ridge = fbm(dx * 2.6 + 11.3, dz * 2.6 + 4.7)
    detail = fbm(dx * 9.0 + 3.1, dz * 9.0 + 17.9)
    rise = t * t * (3.0 - 2.0 * t)
    ridge_h = (30.0 + 150.0 * ridge * ridge + 45.0 * detail) * rise * (0.35 + 0.65 * t)
    h = (rim_h * (1.0 - rise) + (rim_h * 0.35 + 18.0) * rise) + ridge_h
    return px, h, pz


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--rim', type=float, default=0.0)
    ap.add_argument('--min-r', type=float, default=450.0)
    ap.add_argument('--max-r', type=float, default=1000.0)
    args = ap.parse_args()
    for i in range(SEGS):
        best = None
        for k in range(1, ROWS):
            px, h, pz = ring_point(i, k, args.rim)
            r = math.hypot(px, pz)
            if args.min_r <= r <= args.max_r:
                if best is None or h > best[1]:
                    best = (r, h, px, pz, k)
        if best is not None:
            ang = i * 360.0 / SEGS
            print('i=%02d ang=%5.1f r=%6.1f h=%6.1f x=%7.1f z=%7.1f row=%2d' % (
                i, ang, best[0], best[1], best[2], best[3], best[4]))


if __name__ == '__main__':
    main()
