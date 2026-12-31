#!/usr/bin/env python3
"""G-A6 skin speckle metric (skinned actor, 1-spp dusk GI).

Root cause fixed: gi.comp hashes sharcBlock.frameIndex into the per-pixel GI
RNG, but sharcFrameIndex_ only advanced while SHaRC was active. With SHaRC off
(high quality preset) the 1-spp GI noise froze into a screen-space pattern that
NRD, TAA and the temporal passes could not average, showing as bright speckle
on the dark shaded horse coat.

This metric runs the horse capture at 640x360 / 60 frames and 1280x720 /
240 frames, then measures the high-pass (3x3 median) luma statistics inside
the horse torso box:
  * hp_mean: mean absolute high-pass luma
  * speck: percentage of torso pixels with high-pass > 25 levels (salt speckle)
Checks (current captures):
  * hp_mean <= 3.0 and speck <= 1.0% at both resolutions
  * when the pre-fix baseline captures are present, hp_mean must drop to at
    most 0.50x the baseline at 640x360 and 0.60x at 1280x720.

Writes build/tests/skin_speckle_metric.json and skin_speckle_metric.log.

Usage:
  python tools/skin_speckle_metric.py [--skip-run] [--retries 2]
"""
import argparse
import json
import os
import subprocess
import sys

import numpy as np
from PIL import Image, ImageFilter

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TESTS = "build/tests"
TORSO_BOX = (0.36, 0.30, 0.70, 0.55)  # normalized x0, y0, x1, y1 of the horse torso
CASES = [
    ("phase3_horse_skin", "phase3_horse_skin.png", "skin_speckle_before_640.png", 0.50),
    ("phase3_horse_skin_hd", "phase3_horse_skin_hd.png", "skin_speckle_before_hd240.png", 0.60),
]
HP_MEAN_MAX = 3.0
SPECK_MAX_PCT = 1.0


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
        print(f"[skin-speckle] {name}: attempt {attempt} exit {proc.returncode}; retrying")
    return False, f"FAIL after {retries} attempts (exit {last.returncode if last else -1})"


def torso_stats(rel_path):
    path = os.path.join(ROOT, TESTS, rel_path)
    if not os.path.exists(path):
        return None
    im = Image.open(path).convert("RGB")
    luma = np.asarray(im, dtype=np.float32).mean(axis=2)
    med = np.asarray(Image.fromarray(luma.astype(np.uint8)).filter(ImageFilter.MedianFilter(3)),
                     dtype=np.float32)
    hp = np.abs(luma - med)
    h, w = luma.shape
    yy, xx = np.mgrid[0:h, 0:w]
    x0, y0, x1, y1 = TORSO_BOX
    m = (xx > x0 * w) & (xx < x1 * w) & (yy > y0 * h) & (yy < y1 * h)
    return {
        "width": int(w),
        "height": int(h),
        "torsoPx": int(m.sum()),
        "meanLuma": round(float(luma[m].mean()), 2),
        "hpMean": round(float(hp[m].mean()), 3),
        "hpP95": round(float(np.percentile(hp[m], 95.0)), 2),
        "speckPct": round(float(100.0 * (hp[m] > 25.0).mean()), 2),
    }


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--skip-run", action="store_true")
    ap.add_argument("--retries", type=int, default=2)
    args = ap.parse_args()

    results = {"cases": {}, "checks": [], "ok": True}
    lines = []

    for scenario, capture, baseline, ratio_max in CASES:
        if not args.skip_run:
            ok, msg = run_scenario(scenario, args.retries)
            results.setdefault("runs", {})[scenario] = msg
            if not ok:
                results["ok"] = False
        cur = torso_stats(capture)
        base = torso_stats(baseline) if baseline else None
        results["cases"][scenario] = {"capture": capture, "baseline": baseline,
                                      "current": cur, "before": base}
        if cur is None:
            lines.append(f"[skin-speckle] {scenario}: missing capture {capture} -> FAIL")
            results["ok"] = False
            results["checks"].append({"name": scenario + "_capture", "ok": False})
            continue
        before_txt = ""
        ratio = None
        if base is not None and base["hpMean"] > 1e-6:
            ratio = cur["hpMean"] / base["hpMean"]
            results["cases"][scenario]["ratio"] = round(ratio, 3)
            before_txt = f" (before hpMean={base['hpMean']} speck={base['speckPct']}% ratio={ratio:.2f}x)"
        ok_abs = cur["hpMean"] <= HP_MEAN_MAX and cur["speckPct"] <= SPECK_MAX_PCT
        detail = (f"{cur['width']}x{cur['height']} torso hpMean={cur['hpMean']} (<={HP_MEAN_MAX}) "
                  f"hpP95={cur['hpP95']} speck={cur['speckPct']}% (<={SPECK_MAX_PCT}%){before_txt}")
        results["checks"].append({"name": scenario + "_absolute", "ok": bool(ok_abs), "detail": detail})
        lines.append(f"[skin-speckle] {scenario}: {detail} -> {'PASS' if ok_abs else 'FAIL'}")
        if not ok_abs:
            results["ok"] = False
        if ratio is not None:
            ok_rel = ratio <= ratio_max
            rel_detail = (f"hpMean ratio={ratio:.2f}x (need <= {ratio_max:.2f}x) "
                          f"before={base['hpMean']} after={cur['hpMean']}")
            results["checks"].append({"name": scenario + "_vs_before", "ok": bool(ok_rel),
                                      "detail": rel_detail})
            lines.append(f"[skin-speckle] {scenario}_vs_before: {rel_detail} -> "
                         f"{'PASS' if ok_rel else 'FAIL'}")
            if not ok_rel:
                results["ok"] = False

    results["ok"] = bool(results["ok"]) and all(c["ok"] for c in results["checks"])
    lines.append(f"[skin-speckle] overall: {'PASS' if results['ok'] else 'FAIL'}")

    os.makedirs(os.path.join(ROOT, TESTS), exist_ok=True)
    with open(os.path.join(ROOT, TESTS, "skin_speckle_metric.json"), "w", encoding="utf-8") as f:
        json.dump(results, f, indent=2)
    with open(os.path.join(ROOT, TESTS, "skin_speckle_metric.log"), "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print("\n".join(lines))
    return 0 if results["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
