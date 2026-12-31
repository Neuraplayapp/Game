#!/usr/bin/env python3
"""Reflection / ray-reconstruction quality and temporal-stability metrics (L2e).

Runs the capture scenarios, then measures:
  * quality vs a 16-sample-per-pixel GI reference (denoiser off, TAA off):
    mean abs error, RMSE, PSNR and wet-floor RMSE for the raw 1 spp render,
    the NRD REBLUR render and the DLSS Ray Reconstruction render. The denoised
    paths must be closer to the high-spp reference than the raw 1 spp render.
  * moving-camera temporal stability: two consecutive frames of a slow stream
    orbit (capture-frame N and N+1), denoised GI versus raw 1 spp GI. The
    denoised path must have a lower frame-to-frame delta than the raw path.

Writes build/tests/reflection_metrics.json and build/tests/reflection_metrics.log.

Usage:
  python tools/reflection_metrics.py [--skip-run] [--retries 3]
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

QUALITY_SCENARIOS = [
    "phase4_ref_quality_reference",
    "phase4_ref_quality_noisy",
    "phase4_ref_quality_nrd",
    "phase4_ref_quality_rr",
]
STABILITY_SCENARIOS = [
    "phase4_stability_a",
    "phase4_stability_b",
    "phase4_stability_raw_a",
    "phase4_stability_raw_b",
]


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
        time_text = f"attempt {attempt}: exit {proc.returncode}"
        print(f"[reflection-metrics] {name}: {time_text}; retrying")
    return False, f"FAIL after {retries} attempts (exit {last.returncode if last else -1})"


def load_rgb(path):
    return np.asarray(Image.open(path).convert("RGB"), dtype=np.float32)


def image_error(ref, img):
    diff = ref - img
    absdiff = np.abs(diff)
    h = ref.shape[0]
    rs = slice(int(h * 0.55), h)
    rmse = float(np.sqrt(np.mean(diff * diff)))
    psnr = float("inf") if rmse <= 1e-6 else float(20.0 * np.log10(255.0 / rmse))
    return {
        "meanAbs": round(float(absdiff.mean()), 3),
        "rmse": round(rmse, 3),
        "psnr": round(psnr, 3) if psnr != float("inf") else None,
        "floorMeanAbs": round(float(absdiff[rs].mean()), 3),
        "floorRmse": round(float(np.sqrt(np.mean(diff[rs] * diff[rs]))), 3),
        "p95": round(float(np.percentile(absdiff, 95)), 3),
    }


def temporal_delta(a, b):
    diff = a - b
    absdiff = np.abs(diff)
    return {
        "meanAbs": round(float(absdiff.mean()), 3),
        "rmse": round(float(np.sqrt(np.mean(diff * diff))), 3),
        "p95": round(float(np.percentile(absdiff, 95)), 3),
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--skip-run", action="store_true", help="analyze existing captures")
    ap.add_argument("--retries", type=int, default=3)
    args = ap.parse_args()

    os.makedirs(os.path.join(ROOT, TESTS), exist_ok=True)
    run_notes = {}
    ok = True
    scenarios = QUALITY_SCENARIOS + STABILITY_SCENARIOS
    if not args.skip_run:
        for name in scenarios:
            passed, note = run_scenario(name, args.retries)
            run_notes[name] = note
            ok = ok and passed
    for name in scenarios:
        png = os.path.join(ROOT, TESTS, name + ".png")
        if not os.path.exists(png):
            print(f"[reflection-metrics] missing capture {png}")
            ok = False

    result = {"ok": False, "run": run_notes, "quality": {}, "temporal": {}, "checks": []}
    if ok:
        ref = load_rgb(os.path.join(ROOT, TESTS, "phase4_ref_quality_reference.png"))
        for key, name in (("noisy", "phase4_ref_quality_noisy"),
                          ("nrd", "phase4_ref_quality_nrd"),
                          ("rr", "phase4_ref_quality_rr")):
            img = load_rgb(os.path.join(ROOT, TESTS, name + ".png"))
            result["quality"][key] = image_error(ref, img)

        def check(label, passed, detail):
            result["checks"].append({"label": label, "ok": bool(passed), "detail": detail})
            print(f"[reflection-metrics] {label}: {detail} -> {'PASS' if passed else 'FAIL'}")
            return passed

        noisy_rmse = result["quality"]["noisy"]["rmse"]
        nrd_rmse = result["quality"]["nrd"]["rmse"]
        rr_rmse = result["quality"]["rr"]["rmse"]
        ok &= check("nrd_vs_reference",
                    nrd_rmse < noisy_rmse,
                    f"nrd rmse {nrd_rmse:.3f} < noisy rmse {noisy_rmse:.3f}")
        ok &= check("rr_vs_reference",
                    rr_rmse < noisy_rmse,
                    f"rr rmse {rr_rmse:.3f} < noisy rmse {noisy_rmse:.3f}")

        a = load_rgb(os.path.join(ROOT, TESTS, "phase4_stability_a.png"))
        b = load_rgb(os.path.join(ROOT, TESTS, "phase4_stability_b.png"))
        ra = load_rgb(os.path.join(ROOT, TESTS, "phase4_stability_raw_a.png"))
        rb = load_rgb(os.path.join(ROOT, TESTS, "phase4_stability_raw_b.png"))
        result["temporal"]["denoised"] = temporal_delta(a, b)
        result["temporal"]["raw"] = temporal_delta(ra, rb)
        # Frames must actually differ (camera moving) and the denoised path must
        # flicker less than the raw 1 spp path.
        den = result["temporal"]["denoised"]
        raw = result["temporal"]["raw"]
        ok &= check("camera_motion",
                    den["meanAbs"] > 0.25,
                    f"consecutive-frame delta {den['meanAbs']:.3f} > 0.25")
        ok &= check("temporal_stability",
                    den["rmse"] < raw["rmse"],
                    f"denoised delta rmse {den['rmse']:.3f} < raw {raw['rmse']:.3f}")

        # Log markers for the RR capture and the high-spp reference.
        ref_log = open(os.path.join(ROOT, TESTS, "phase4_ref_quality_reference.log"),
                       encoding="utf-8", errors="replace").read()
        rr_log = open(os.path.join(ROOT, TESTS, "phase4_ref_quality_rr.log"),
                      encoding="utf-8", errors="replace").read()
        ok &= check("reference_spp", "giSpp=16" in ref_log, "reference log has giSpp=16")
        ok &= check("rr_active", "Ray Reconstruction active" in rr_log, "RR capture ran RR")

    result["ok"] = bool(ok)
    with open(os.path.join(ROOT, TESTS, "reflection_metrics.json"), "w", encoding="utf-8") as f:
        json.dump(result, f, indent=2)
    print(f"[reflection-metrics] overall: {'PASS' if ok else 'FAIL'}")
    print(f"[reflection-metrics] wrote {TESTS}/reflection_metrics.json")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
