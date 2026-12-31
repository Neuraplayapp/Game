#!/usr/bin/env python3
"""G-A6 sun-shadow bias metric (RT sun shadows, no cascades).

Runs the flat-ground stone pillar scenario (soft sun penumbra, low sun) and
measures three things from the capture:

  * contact_shadow: ground immediately beside the pillar base is dark relative
    to open sunlit ground -> no peter-panning gap between wall base and shadow.
  * lit_acne: relative luminance variation of a sunlit ground patch stays low
    -> no shadow acne / speckle on lit ground.
  * penumbra_blend: a horizontal profile across the shadow edge (smoothed) has
    a real, smooth penumbra: contrast 15-65%, 20-80% transition width 4-60 px,
    largest smoothed step <= 8% of the range and total variation <= 1.5x the
    range (no hard step, double edge or banding). The engine uses RT sun
    shadows rather than cascaded shadow maps, so this penumbra continuity
    replaces the cascade-blend metric.

Writes build/tests/shadow_bias_metric.json and build/tests/shadow_bias_metric.log.

Usage:
  python tools/shadow_bias_metric.py [--skip-run] [--retries 2]
"""
import argparse
import json
import os
import subprocess
import sys

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TESTS = "build/tests"
SCENARIO = "dir_shadow_bias"

LIT_RECT = (520, 230, 600, 300)
CONTACT_RECT = (300,195,335,215)
SHADOW_RECT = (200, 240, 260, 265)
PROFILE_ROW = 240
PROFILE_X0 = 280
PROFILE_X1 = 420
PROFILE_SMOOTH = 25


def run_scenario(name, retries):
    runner = os.path.join(ROOT, "tools", "run_scripted_test.py")
    scenario = os.path.join("tools", "tests", name + ".json")
    last = None
    for attempt in range(1, retries + 1):
        proc = subprocess.run([sys.executable, runner, scenario], cwd=ROOT,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              text=True, encoding="utf-8", errors="replace")
        last = proc
        if proc.returncode == 0 and f"PASS {name}" in proc.stdout:
            return True, f"PASS on attempt {attempt}"
    return False, f"FAIL after {retries} attempts (exit {last.returncode if last else -1})"


def rect_stats(luma, rect):
    x0, y0, x1, y1 = rect
    r = luma[y0:y1, x0:x1]
    mean = float(r.mean())
    return mean, float(r.std() / max(mean, 1e-6))


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--skip-run", action="store_true")
    ap.add_argument("--retries", type=int, default=2)
    args = ap.parse_args()

    result = {"ok": True, "checks": []}
    lines = []
    if not args.skip_run:
        ok, msg = run_scenario(SCENARIO, args.retries)
        result["run"] = msg
        if not ok:
            result["ok"] = False
            lines.append(f"[shadow-bias] run {SCENARIO}: {msg} -> FAIL")

    path = os.path.join(ROOT, TESTS, "dir_shadow_bias.png")
    if not os.path.exists(path):
        print(json.dumps({"ok": False, "error": f"missing capture {path}"}))
        return 1
    img = np.asarray(Image.open(path).convert("RGB"), dtype=np.float32)
    luma = img.mean(axis=2)

    lit_mean, lit_std = rect_stats(luma, LIT_RECT)
    contact_mean, contact_std = rect_stats(luma, CONTACT_RECT)
    shadow_mean, shadow_std = rect_stats(luma, SHADOW_RECT)

    seg = luma[PROFILE_ROW, PROFILE_X0:PROFILE_X1]
    kernel = PROFILE_SMOOTH
    sm = np.convolve(seg, np.ones(kernel) / kernel, mode="valid")
    lo = float(sm[:10].mean())
    hi = float(sm[-10:].mean())
    rng = hi - lo
    contrast = rng / max(hi, 1e-6)
    width = -1
    if rng > 1e-3:
        i25 = np.where(sm >= lo + 0.25 * rng)[0]
        i75 = np.where(sm >= lo + 0.75 * rng)[0]
        if len(i25) and len(i75):
            width = int(i75[0] - i25[0])
    max_step = float(np.abs(np.diff(sm)).max()) if len(sm) > 1 else 0.0
    total_var = float(np.abs(np.diff(sm)).sum()) if len(sm) > 1 else 0.0
    tv_ratio = total_var / max(rng, 1e-6)

    result["measure"] = {
        "lit": {"mean": round(lit_mean, 2), "relStd": round(lit_std, 4)},
        "contact": {"mean": round(contact_mean, 2), "relStd": round(contact_std, 4)},
        "shadow": {"mean": round(shadow_mean, 2), "relStd": round(shadow_std, 4)},
        "penumbra": {
            "row": PROFILE_ROW, "x0": PROFILE_X0, "x1": PROFILE_X1, "smooth": PROFILE_SMOOTH,
            "lo": round(lo, 2), "hi": round(hi, 2), "contrast": round(contrast, 3),
            "width25_75": width, "maxStep": round(max_step, 3),
            "range": round(rng, 3), "totalVariationRatio": round(tv_ratio, 3),
        },
    }

    def check(name, cond, detail):
        result["checks"].append({"name": name, "ok": bool(cond), "detail": detail})
        if not cond:
            result["ok"] = False
        lines.append(f"[shadow-bias] {name}: {detail} -> {'PASS' if cond else 'FAIL'}")

    ratio_contact = contact_mean / max(lit_mean, 1e-6)
    ratio_shadow = shadow_mean / max(lit_mean, 1e-6)
    check("contact_shadow",
          ratio_contact <= 0.82 and ratio_shadow <= 0.85,
          f"contact/lit={ratio_contact:.3f} (<=0.82) shadow/lit={ratio_shadow:.3f} (<=0.85)")
    check("lit_acne",
          lit_std <= 0.10,
          f"lit relStd={lit_std:.4f} (<=0.10)")
    check("penumbra_blend",
          contrast >= 0.15 and contrast <= 0.65 and 4 <= width <= 60 and
          max_step <= 0.08 * rng and tv_ratio <= 1.5,
          f"contrast={contrast:.3f} (0.15..0.65) width={width} px (4..60) "
          f"maxStep={max_step:.2f} (<= {0.08 * rng:.2f}) tvRatio={tv_ratio:.3f} (<=1.5)")

    result["ok"] = bool(result["ok"]) and all(c["ok"] for c in result["checks"])
    lines.append(f"[shadow-bias] overall: {'PASS' if result['ok'] else 'FAIL'}")

    with open(os.path.join(ROOT, TESTS, "shadow_bias_metric.json"), "w", encoding="utf-8") as f:
        json.dump(result, f, indent=2)
    with open(os.path.join(ROOT, TESTS, "shadow_bias_metric.log"), "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print("\n".join(lines))
    return 0 if result["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
