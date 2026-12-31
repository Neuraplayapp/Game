#!/usr/bin/env python3
"""Assemble the Phase 2 gate film from existing deterministic captures."""
from PIL import Image, ImageDraw

FRAMES = [
    ("build/tests/gate_film_01_intact.png", "1. Test wall intact"),
    ("build/tests/gate_film_02_break.png", "2. Wall breaks into 40 chunks"),
    ("build/tests/gate_film_03_settled.png", "3. Chunks settle, dust drifts"),
    ("build/tests/gate_film_04_saved.png", "4. Save: manifest written with broken chunks"),
    ("build/tests/gate_film_05_loaded.png", "5. Load: same hash, broken wall restored"),
    ("build/tests/gate_film_end.png", "6. Load then break further within budget"),
]

W, H = 640, 360
images = []
for path, caption in FRAMES:
    try:
        im = Image.open(path).convert("RGB")
    except OSError:
        continue
    im = im.resize((W, H))
    draw = ImageDraw.Draw(im)
    draw.rectangle([0, H - 26, W, H], fill=(0, 0, 0))
    draw.text((8, H - 20), caption, fill=(255, 255, 255))
    images.append(im)

if not images:
    raise SystemExit("no frames found")

images[0].save("build/screenshots/phase2_gate_film.gif", save_all=True,
               append_images=images[1:], duration=900, loop=0)
sheet = Image.new("RGB", (W * 2, H * 3), (0, 0, 0))
for i, im in enumerate(images[:6]):
    sheet.paste(im, ((i % 2) * W, (i // 2) * H))
sheet.save("build/screenshots/phase2_gate_film_sheet.png")
print("wrote", len(images), "frames: build/screenshots/phase2_gate_film.gif and phase2_gate_film_sheet.png")
