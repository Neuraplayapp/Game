"""Generate a small procedural equirectangular Radiance HDR sky.

Usage: python tools/gen_sky.py assets/sky.hdr
Matches the engine's default sun direction (0.4, 0.7, 0.6).
"""
import math
import sys


def normalize(v):
    length = math.sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])
    return (v[0] / length, v[1] / length, v[2] / length) if length else (0.0, 0.0, 1.0)


def mix(a, b, t):
    return (a[0] + (b[0] - a[0]) * t,
            a[1] + (b[1] - a[1]) * t,
            a[2] + (b[2] - a[2]) * t)


def smoothstep(edge0, edge1, x):
    if edge0 == edge1:
        return 0.0
    t = max(0.0, min(1.0, (x - edge0) / (edge1 - edge0)))
    return t * t * (3.0 - 2.0 * t)


SUN_DIR = normalize((0.4, 0.7, 0.6))


def sky_color(d):
    y = d[1]
    horizon = (0.85, 0.88, 0.95)
    zenith = (0.08, 0.22, 0.62)
    if y >= 0.0:
        col = mix(horizon, zenith, y ** 0.45)
        # Soft cloud bands.
        band = 0.5 + 0.5 * math.sin(d[0] * 11.0 + d[2] * 7.0)
        cloud = smoothstep(0.15, 0.65, y) * smoothstep(0.4, 0.9, band) * 0.35
        col = mix(col, (1.15, 1.18, 1.25), cloud)
    else:
        t = min(1.0, -y * 9.0)
        col = mix((horizon[0] * 0.55, horizon[1] * 0.55, horizon[2] * 0.55),
                  (0.025, 0.024, 0.022), t)

    cos_angle = max(0.0, d[0] * SUN_DIR[0] + d[1] * SUN_DIR[1] + d[2] * SUN_DIR[2])
    angle = math.acos(min(1.0, cos_angle))
    disc = smoothstep(math.cos(0.045), math.cos(0.02), cos_angle) * 60.0
    glow = math.exp(-(angle * angle) / (0.22 * 0.22)) * 3.0
    sun = disc + glow
    col = (col[0] + sun * 1.0, col[1] + sun * 0.92, col[2] + sun * 0.78)
    return col


def to_rgbe(rgb):
    r, g, b = rgb
    m = max(r, g, b)
    if m < 1e-32:
        return (0, 0, 0, 0)
    mantissa, exponent = math.frexp(m)
    scale = mantissa * 256.0 / m
    return (max(0, min(255, int(r * scale))),
            max(0, min(255, int(g * scale))),
            max(0, min(255, int(b * scale))),
            max(0, min(255, exponent + 128)))


def main():
    out_path = sys.argv[1] if len(sys.argv) > 1 else "assets/sky.hdr"
    width, height = 512, 256
    with open(out_path, "wb") as f:
        f.write(b"#?RADIANCE\n")
        f.write(b"FORMAT=32-bit_rle_rgbe\n\n")
        f.write(("-Y %d +X %d\n" % (height, width)).encode("ascii"))
        for y in range(height):
            phi = (0.5 - (y + 0.5) / height) * math.pi
            cphi = math.cos(phi)
            sphi = math.sin(phi)
            row = bytearray()
            for x in range(width):
                theta = ((x + 0.5) / width - 0.5) * 2.0 * math.pi
                d = (cphi * math.cos(theta), sphi, cphi * math.sin(theta))
                row.extend(to_rgbe(sky_color(d)))
            f.write(row)
    print("wrote", out_path, width, "x", height)


if __name__ == "__main__":
    main()
