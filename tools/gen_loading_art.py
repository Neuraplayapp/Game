"""Paints the loading screen picture: dawn over the hemlock forest, a castle, a river, a lone traveller.

  python tools/gen_loading_art.py      writes assets/loading/hemlock_vale.jpg

Needs numpy and Pillow. The game only needs the finished picture; replace it with any 16:9 image.
"""
import math
import os
import random

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

W, H, S = 1920, 1080, 2
OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'assets', 'loading', 'hemlock_vale.jpg')
rng = random.Random(1184)
nrng = np.random.default_rng(1184)
SUN = (1235, 505)


def smooth_noise(w, h, cell, seed):
    g = np.random.default_rng(seed).random((h // cell + 3, w // cell + 3)).astype(np.float32)
    im = Image.fromarray((g * 255).astype(np.uint8)).resize(((w // cell + 3) * cell, (h // cell + 3) * cell), Image.BICUBIC)
    return np.asarray(im, np.float32)[:h, :w] / 255.0


def clouds(w, h, seed):
    total, amp, norm = 0.0, 1.0, 0.0
    for k, cell in enumerate((320, 160, 80, 40, 20)):
        total = total + amp * smooth_noise(w, h, cell, seed + k)
        norm += amp
        amp *= 0.55
    return total / norm


def mix(a, b, t):
    return a + (b - a) * t


yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
sun = np.hypot((xx - SUN[0]) / 1.25, yy - SUN[1])

# --- sky
stops = [(0, (34, 48, 66)), (260, (74, 92, 108)), (430, (158, 150, 138)), (560, (232, 190, 140)), (1080, (236, 200, 156))]
sky = np.zeros((H, W, 3), np.float32)
for (y0, c0), (y1, c1) in zip(stops, stops[1:]):
    t = np.clip((yy - y0) / (y1 - y0), 0, 1)[..., None]
    band = ((yy >= y0) & (yy < y1))[..., None]
    sky = np.where(band, mix(np.array(c0, np.float32), np.array(c1, np.float32), t), sky)
wisps = clouds(W, H, 5)
streaks = np.asarray(Image.fromarray((clouds(W, H, 11) * 255).astype(np.uint8)).resize((W, H * 3), Image.BICUBIC).crop((0, H, W, 2 * H)), np.float32) / 255
c = np.clip((0.55 * wisps + 0.45 * streaks - 0.50) * 4.2, 0, 1) * np.clip(1.15 - yy / 620, 0, 1)
lit = np.exp(-sun / 420)[..., None]
sky = mix(sky, np.array((118, 112, 116), np.float32) + lit * np.array((130, 84, 34), np.float32), c[..., None] * 0.62)
sky += np.exp(-(sun / 60) ** 1.4)[..., None] * np.array((150, 128, 84), np.float32)
sky += np.exp(-sun / 210)[..., None] * np.array((92, 58, 22), np.float32)
canvas = np.clip(sky, 0, 255)


def paint(mask, colour, lift=0.0):
    """Lay a silhouette over the picture, warmer and brighter where the low sun shines through the haze."""
    global canvas
    m = (np.asarray(mask.resize((W, H), Image.LANCZOS), np.float32) / 255.0)[..., None]
    warm = np.exp(-sun / 330)[..., None] * np.array((120, 78, 34), np.float32) * lift
    canvas = canvas * (1 - m) + np.clip(np.array(colour, np.float32) + warm, 0, 255) * m


def haze(level, height, amount, colour=(226, 196, 160)):
    global canvas
    n = clouds(W, H, int(level) + 31)
    d = np.exp(-((yy - level) / height) ** 2) * (0.45 + 0.9 * n) * amount
    warm = np.array(colour, np.float32) + np.exp(-sun / 380)[..., None] * np.array((28, 14, 0), np.float32)
    canvas = mix(canvas, np.clip(warm, 0, 255), np.clip(d, 0, 0.92)[..., None])


def ridge(base, height, rough, seed):
    n = np.zeros(W * S)
    amp, cell = 1.0, 900
    r = np.random.default_rng(seed)
    x = np.arange(W * S)
    while cell > 8:
        k = r.random(W * S // cell + 3)
        i = x // cell
        t = x % cell / cell
        t = t * t * (3 - 2 * t)
        n += amp * (k[i] * (1 - t) + k[i + 1] * t)
        amp *= rough
        cell //= 2
    n = (n - n.min()) / (n.max() - n.min())
    return (base - n * height) * S


def land(line):
    m = Image.new('L', (W * S, H * S), 0)
    ImageDraw.Draw(m).polygon([(0, H * S)] + [(i, float(line[i])) for i in range(0, W * S, 3)] + [(W * S, H * S)], fill=255)
    return m


def hemlock(d, x, y, h, lean=0.0):
    """One tree: a thin top that nods, drooping boughs of uneven length, gaps showing the trunk."""
    h, x, y = h * S, x * S, y * S
    trunk = max(h * 0.011, 1.2)
    nod = rng.uniform(-0.03, 0.03) * h
    d.polygon([(x - trunk, y), (x + trunk, y), (x + lean * h + nod + 0.8, y - h), (x + lean * h + nod - 0.8, y - h)], fill=255)
    t = 0.10 + rng.uniform(0, 0.08)
    while t < 0.985:
        cy = y - h * t
        cx = x + lean * h * t + nod * max(t - 0.8, 0) * 5
        reach = h * 0.20 * (1 - t) ** 0.82 + h * 0.006
        for side in (-1, 1):
            if rng.random() < 0.10 * (1 - t):
                continue
            r = reach * rng.uniform(0.62, 1.12)
            droop = r * rng.uniform(0.22, 0.46)
            thick = r * rng.uniform(0.16, 0.26) + 1.4
            top = [(cx, cy - thick * 0.6), (cx + side * r * 0.5, cy - thick * 0.35 + droop * 0.18), (cx + side * r, cy + droop)]
            low = []
            n = max(3, int(r / (5 * S)))
            for k in range(n, 0, -1):
                f = k / n
                low.append((cx + side * r * f * rng.uniform(0.93, 1.0), cy + droop * f ** 1.6 + thick * rng.uniform(0.5, 1.5) * (1.15 - 0.55 * f)))
                low.append((cx + side * r * (f - 0.5 / n), cy + droop * f ** 1.6 + thick * 0.25))
            d.polygon(top + low + [(cx, cy + thick * 0.7)], fill=255)
        t += rng.uniform(0.016, 0.030) * (1.15 - 0.45 * t)


def forest(line, count, lo, hi, spread=1.0, keep=lambda x: True):
    m = land(line)
    d = ImageDraw.Draw(m)
    for _ in range(count):
        x = rng.uniform(-30, W + 30)
        if not keep(x):
            continue
        y = float(line[int(min(max(x, 0), W - 1) * S)]) / S + 5
        hemlock(d, x, y, rng.uniform(lo, hi) * (1 + 0.25 * math.sin(x / 90)) * spread, rng.uniform(-0.012, 0.012))
    return m


# --- far mountains
paint(land(ridge(560, 235, 0.52, 3)), (150, 146, 146), 1.0)
haze(560, 95, 0.55)
paint(land(ridge(610, 185, 0.50, 8)), (118, 120, 124), 0.9)
haze(610, 80, 0.55)

# --- the castle on its hill
hill = ridge(650, 60, 0.45, 14)
bump = 150 * np.exp(-(((np.arange(W * S) / S) - 640) / 210) ** 2)
hill -= bump * S
m = forest(hill, 240, 26, 52, keep=lambda x: not 545 < x < 735)
d = ImageDraw.Draw(m)
ground = min(float(hill[k * S]) / S for k in range(560, 721))


def tower(x, w, top, roof=0.0):
    x0, x1, y1 = x * S, (x + w) * S, (ground + 40) * S
    d.rectangle([x0, top * S, x1, y1], fill=255)
    if roof:
        d.polygon([(x0 - 3 * S, top * S), (x1 + 3 * S, top * S), ((x0 + x1) / 2, (top - roof) * S)], fill=255)
    else:
        d.rectangle([x0 - 2 * S, top * S, x1 + 2 * S, (top + 5) * S], fill=255)
        n = max(3, int(w / 7))
        for k in range(n):
            a = x0 - 2 * S + (x1 - x0 + 4 * S) * (k + 0.12) / n
            d.rectangle([a, (top - 6) * S, a + (x1 - x0) * 0.55 / n, top * S], fill=255)


g = ground
tower(556, 168, g - 26)
tower(548, 24, g - 62)
tower(706, 25, g - 58)
tower(596, 88, g - 72)
tower(588, 20, g - 104, 34)
tower(668, 22, g - 98, 38)
tower(622, 34, g - 132)
tower(648, 12, g - 158, 26)
d.line([(654 * S, (g - 184) * S), (654 * S, (g - 200) * S)], fill=255, width=S)
d.polygon([(654 * S, (g - 200) * S), (674 * S, (g - 195) * S), (654 * S, (g - 189) * S)], fill=255)
paint(m, (88, 93, 98), 0.85)
glow = Image.new('L', (W, H), 0)
gd = ImageDraw.Draw(glow)
for x, y in ((610, g - 48), (640, g - 52), (668, g - 46), (638, g - 108), (597, g - 86), (678, g - 80), (576, g - 14), (712, g - 38)):
    gd.rectangle([x, y, x + 2, y + 5], fill=255)
lamp = np.asarray(glow, np.float32)[..., None] / 255
soft = np.asarray(glow.filter(ImageFilter.GaussianBlur(7)), np.float32)[..., None] / 255
canvas = np.clip(canvas * (1 - lamp) + lamp * np.array((255, 206, 122), np.float32) + soft * np.array((900, 560, 200), np.float32) * 0.8, 0, 255)
haze(660, 70, 0.62)

# --- forest in layers, nearer and darker
paint(forest(ridge(730, 55, 0.5, 21), 210, 62, 112), (74, 84, 86), 0.75)
haze(728, 62, 0.60)
paint(forest(ridge(790, 45, 0.5, 27), 120, 118, 190, keep=lambda x: not 840 < x < 1330 or rng.random() < 0.25), (48, 60, 60), 0.62)
haze(800, 60, 0.50, (214, 186, 152))

# --- river, with the sky in it
river = Image.new('L', (W * S, H * S), 0)
left = [(1085, 806), (1010, 836), (1010, 868), (890, 912), (700, 978), (540, 1080)]
right = [(1390, 1080), (1330, 978), (1235, 912), (1190, 868), (1120, 836), (1128, 806)]


def curve(points):
    out = []
    for i in range(len(points) - 1):
        p0, p1, p2, p3 = (points[max(min(i + k, len(points) - 1), 0)] for k in (-1, 0, 1, 2))
        for s in range(14):
            t = s / 14
            out.append(tuple(S * 0.5 * (2 * p1[a] + (p2[a] - p0[a]) * t + (2 * p0[a] - 5 * p1[a] + 4 * p2[a] - p3[a]) * t * t
                                        + (3 * p1[a] - p0[a] - 3 * p2[a] + p3[a]) * t ** 3) for a in (0, 1)))
    return out + [(points[-1][0] * S, points[-1][1] * S)]


bank = ridge(812, 14, 0.5, 33)
paint(land(bank), (40, 48, 44), 0.5)
ImageDraw.Draw(river).polygon(curve(left) + curve(right), fill=255)
rm = (np.asarray(river.resize((W, H), Image.LANCZOS), np.float32) / 255)[..., None]
wave = (smooth_noise(W, H, 24, 71) - 0.5) * 26 * np.clip((yy - 800) / 280, 0.1, 1)
sx = np.clip(xx + wave, 0, W - 1).astype(int)
sy = np.clip(806 - (yy - 806) * 1.55 + (smooth_noise(W, H, 10, 72) - 0.5) * 16, 0, H - 1).astype(int)
mirror = canvas[sy, sx] * 0.80 + np.array((6, 10, 14), np.float32)
# Sunlight on the water: thin level ripples, longer and wider apart toward the viewer.
depth = np.clip((yy - 806) / 274, 0, 1)
rows = np.asarray(Image.fromarray((nrng.random((150, 60)) * 255).astype(np.uint8)).resize((W, H), Image.BICUBIC), np.float32) / 255
wide = np.asarray(Image.fromarray((nrng.random((60, 26)) * 255).astype(np.uint8)).resize((W, H), Image.BICUBIC), np.float32) / 255
ripple = np.clip((mix(rows, wide, depth) - 0.56) * 5, 0, 1)
glint = np.exp(-((xx - 1128 - (yy - 806) * 0.10) / (20 + (yy - 806) * 0.42)) ** 2) * ripple * np.clip((yy - 806) / 40, 0, 1)
mirror += glint[..., None] * np.array((120, 88, 48), np.float32)
canvas = np.clip(canvas * (1 - rm) + mirror * rm, 0, 255)
haze(826, 34, 0.55, (228, 196, 158))

# --- near banks, stones, ferns, the traveller with a lantern
near = ridge(1010, 46, 0.5, 41)
xs = np.arange(W * S) / S
near -= S * (120 * np.exp(-((xs - 180) / 330) ** 2) + 150 * np.exp(-((xs - 1790) / 300) ** 2))
near += S * 170 * np.exp(-((xs - 960) / 300) ** 4)
m = forest(near, 26, 250, 470, keep=lambda x: x < 330 or x > 1560)
d = ImageDraw.Draw(m)
for x, y, h in ((70, 1060, 940), (232, 1040, 760), (1846, 1050, 980), (1698, 1030, 720), (-10, 1080, 800), (1935, 1070, 760)):
    hemlock(d, x, y, h, 0.004 * (1 if x < 900 else -1))
for _ in range(170):
    x = rng.uniform(0, W)
    y = float(near[int(x) * S]) / S
    if y > H:
        continue
    r = rng.uniform(16, 44)
    for k in range(rng.randint(6, 10)):  # a fern: arching fronds
        a = rng.uniform(-1.25, 1.25)
        pts = [(x + r * math.sin(a) * t, y - r * math.cos(a) * t + r * 0.55 * t ** 2.4) for t in (0, 0.25, 0.5, 0.75, 1)]
        for i, (px, py) in enumerate(pts[1:], 1):
            w = r * 0.20 * (1 - i / 5.2)
            d.polygon([(pts[i - 1][0] * S, pts[i - 1][1] * S), (px * S, (py - w) * S), ((px + w) * S, py * S), (px * S, (py + w) * S)], fill=255)
paint(m, (15, 21, 20), 0.20)

man = Image.new('L', (W * S, H * S), 0)
d = ImageDraw.Draw(man)
mx, my, u = 1478, float(near[1478 * S]) / S + 4, 1.22


def shape(points):
    d.polygon([((mx + a * u) * S, (my - b * u) * S) for a, b in points], fill=255)


d.ellipse([(mx - 30 * u) * S, (my - 7) * S, (mx + 34 * u) * S, (my + 12) * S], fill=255)
shape([(-8, 0), (-6, 30), (-1, 30), (-2, 0)])
shape([(3, 0), (1, 30), (7, 30), (9, 0)])
shape([(-15, 10), (-11, 34), (-10, 54), (-5, 62), (5, 62), (9, 54), (10, 34), (13, 14), (6, 17), (0, 12), (-7, 16)])  # cloak
shape([(-6, 60), (-7, 69), (-4, 76), (1, 78), (6, 74), (7, 67), (5, 60)])  # hood
shape([(7, 55), (19, 45), (20, 48), (8, 60)])  # arm
d.line([((mx + 19 * u) * S, (my - 46 * u) * S), ((mx + 19 * u) * S, (my - 38 * u) * S)], fill=255, width=S)
d.line([((mx - 13 * u) * S, my * S), ((mx - 17 * u) * S, (my - 84 * u) * S)], fill=255, width=int(2.2 * S))  # staff
paint(man, (13, 17, 17), 0.12)
lx, ly = mx + 19 * u, my - 34 * u
r = np.hypot(xx - lx, yy - ly)
canvas = np.clip(canvas + np.exp(-(r / 5.0) ** 2)[..., None] * np.array((255, 214, 140), np.float32)
                 + np.exp(-r / 30)[..., None] * np.array((150, 88, 30), np.float32), 0, 255)

# --- birds, light through the trees, finish
sheet = Image.new('L', (W * S, H * S), 0)
d = ImageDraw.Draw(sheet)
for x, y, s in ((905, 300, 9), (932, 284, 8), (960, 292, 7), (884, 318, 7), (1002, 316, 6), (846, 296, 6), (1034, 298, 5)):
    for k in (-1, 1):
        d.line([(x * S, y * S), ((x + k * s * 0.55) * S, (y - s * 0.42) * S), ((x + k * s) * S, (y - s * 0.12) * S)], fill=235, width=int(1.5 * S))
paint(sheet, (52, 58, 64))
angle = np.arctan2(yy - SUN[1], xx - SUN[0])
beams = np.interp(angle, np.linspace(-math.pi, math.pi, 260), np.convolve(nrng.random(262), np.ones(3) / 3, 'valid'))
beams = np.clip((beams - 0.45) * 2.6, 0, 1) * np.exp(-sun / 430) * np.clip((yy - SUN[1] + 60) / 200, 0, 1)
canvas += beams[..., None] * np.array((74, 52, 26), np.float32)
vig = np.clip(1.10 - 0.62 * (((xx - W / 2) / (W / 2)) ** 2 * 0.55 + ((yy - H * 0.46) / (H / 2)) ** 2 * 0.62), 0.25, 1)
canvas *= vig[..., None]
canvas *= (1 - 0.55 * np.clip((yy - 860) / 220, 0, 1))[..., None]  # room for the text
grey = canvas.mean(axis=2, keepdims=True)
canvas = mix(grey, canvas, 1.08)
canvas += nrng.normal(0, 2.4, (H, W, 1)).astype(np.float32)
os.makedirs(os.path.dirname(OUT), exist_ok=True)
Image.fromarray(np.clip(canvas, 0, 255).astype(np.uint8)).save(OUT, quality=92)
print(OUT, os.path.getsize(OUT) // 1024, 'KB')
