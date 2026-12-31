#!/usr/bin/env python3
"""Pixel assertions for the dwarf skin/tattoo fix (verify_dwarf_material.json).

Loads the two close-up captures taken through the character creation preview
(shoulder + torso) and checks the preview column for:
  - tattoo/skin edge sharpness: the albedo-derived POM smear blurred and
    ghosted the tattoo strokes; with POM off the top-gradient band is crisp,
  - natural skin saturation: the washed pale reading had desaturated skin,
  - no highlight blow-out (oily/washed washout) in the skin region.

Exit 0 and print a PASS line when all checks hold.
"""
import os
import sys

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
# Character creation preview column (1280x720 capture, UI glass panels on the
# left and right, bottom hint text below y=600).
CROP = (370, 40, 810, 600)

CHECKS = {
    "verify_dwarf_material_shoulder.png": {"sharp_min": 0.18, "sat_min": 0.22, "bright_max": 0.15},
    "verify_dwarf_material_torso.png": {"sharp_min": 0.18, "sat_min": 0.25, "bright_max": 0.15},
}


def measure(path):
    im = np.asarray(Image.open(path).convert("RGB")).astype(np.float32) / 255.0
    x0, y0, x1, y1 = CROP
    a = im[y0:y1, x0:x1]
    luma = 0.299 * a[..., 0] + 0.587 * a[..., 1] + 0.114 * a[..., 2]
    gy, gx = np.gradient(luma)
    mag = np.hypot(gx, gy)
    top = np.percentile(mag, 99.5)
    sharp = float(mag[mag >= top].mean()) if top > 0.0 else 0.0
    mx = a.max(-1)
    mn = a.min(-1)
    sat = np.where(mx > 1e-4, (mx - mn) / np.maximum(mx, 1e-4), 0.0)
    skin = (luma > 0.20) & (luma < 0.85)
    sat_mean = float(sat[skin].mean()) if skin.any() else 0.0
    bright = float((luma > 0.85).mean())
    return sharp, sat_mean, bright


def main():
    failures = []
    readings = []
    for name, limits in CHECKS.items():
        path = os.path.join(ROOT, "build", "tests", name)
        if not os.path.isfile(path):
            failures.append(f"missing capture {name}")
            continue
        sharp, sat, bright = measure(path)
        ok = (sharp >= limits["sharp_min"] and sat >= limits["sat_min"] and
              bright <= limits["bright_max"])
        readings.append(f"{name}: sharp={sharp:.3f} sat={sat:.3f} bright={bright:.3f}")
        if not ok:
            failures.append(
                f"{name}: sharp={sharp:.3f} (>= {limits['sharp_min']}) sat={sat:.3f} "
                f"(>= {limits['sat_min']}) bright={bright:.3f} (<= {limits['bright_max']})")
    for r in readings:
        print("[dwarf-material] " + r)
    if failures:
        for f in failures:
            print("[dwarf-material] FAIL: " + f)
        print("[dwarf-material] -> FAIL")
        return 1
    print("[dwarf-material] crisp=1 saturated=1 notWashed=1 -> PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
