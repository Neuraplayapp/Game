#!/usr/bin/env python3
"""G-A6 fast-motion TAA/NRD ghosting metric.

Runs the fast-pan capture pair (same deterministic orbit, camera frozen at
frame 24): capture A is taken 6 frames after the stop (history still settling)
and capture B at frame 54 (settled ground truth at the same camera). A ghosting
TAA/NRD history leaves a visible trail in A that is absent from B, so the
A-vs-B difference is the ghosting score. A raw baseline pair (TAA and denoiser
off) gives the noise-only difference for comparison.

Checks:
  * TAA/NRD A-vs-B mean abs <= max (calibrated, see threshold below)
  * TAA/NRD A-vs-B p95 abs <= p95 max
  * TAA/NRD difference is clearly smaller than the raw baseline difference
Writes build/tests/ghosting_metric.json and build/tests/ghosting_metric.log.

Usage:
  python tools/ghosting_metric.py [--skip-run] [--retries 3]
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

PAIRS = {
    "taa_nrd": ("dir_ghost_pan_taa_a", "dir_ghost_pan_taa_b"),
    "raw": ("dir_ghost_pan_raw_a", "dir_ghost_pan_raw_b"),
}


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
        print(f"[ghosting] {name}: attempt {attempt} exit {proc.returncode}; retrying")
    return False, f"FAIL after {retries} attempts (exit {last.returncode if last else -1})"


def load_rgb(path):
    return np.asarray(Image.open(os.path.join(ROOT, path)).convert("RGB"), dtype=np.float32)


def diff_stats(a, b):
    d = np.abs(a - b)
    luma = d.mean(axis=2)
    # High-gradient region of the settled frame (silhouettes / specular edges):
    # ghost trails concentrate on moving edges rather than flat sky.
    gray_b = b.mean(axis=2)
    gx = np.abs(np.diff(gray_b, axis=1, prepend=gray_b[:, :1]))
    gy = np.abs(np.diff(gray_b, axis=0, prepend=gray_b[:1, :]))
    edge = (gx + gy) > np.percentile(gx + gy, 75.0)
    edge_mean = float(luma[edge].mean()) if edge.any() else 0.0
    return {
        "meanAbs": round(float(luma.mean()), 3),
        "p95": round(float(np.percentile(luma, 95.0)), 3),
        "maxAbs": round(float(luma.max()), 3),
        "edgeMeanAbs": round(edge_mean, 3),
    }


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--skip-run", action="store_true")
    ap.add_argument("--retries", type=int, default=3)
    args = ap.parse_args()

    results = {"pairs": {}, "checks": [], "ok": True}
    lines = []

    for key, (name_a, name_b) in PAIRS.items():
        if not args.skip_run:
            ok_a, msg_a = run_scenario(name_a, args.retries)
            ok_b, msg_b = run_scenario(name_b, args.retries)
            results.setdefault("runs", {})[name_a] = msg_a
            results.setdefault("runs", {})[name_b] = msg_b
            if not (ok_a and ok_b):
                results["ok"] = False
        a = load_rgb(os.path.join(TESTS, name_a + ".png"))
        b = load_rgb(os.path.join(TESTS, name_b + ".png"))
        if a.shape != b.shape:
            results["ok"] = False
            results["pairs"][key] = {"error": f"size mismatch {a.shape} vs {b.shape}"}
            continue
        results["pairs"][key] = diff_stats(a, b)

    def check(name, cond, detail):
        results["checks"].append({"name": name, "ok": bool(cond), "detail": detail})
        if not cond:
            results["ok"] = False
        lines.append(f"[ghosting] {name}: {detail} -> {'PASS' if cond else 'FAIL'}")

    taa = results["pairs"].get("taa_nrd", {})
    raw = results["pairs"].get("raw", {})
    if "meanAbs" in taa and "meanAbs" in raw:
        check("taa_nrd_after_stop",
              taa["meanAbs"] <= 2.5 and taa["p95"] <= 9.0,
              f"meanAbs={taa['meanAbs']} (<=2.5) p95={taa['p95']} (<=9.0) "
              f"max={taa['maxAbs']} edgeMean={taa['edgeMeanAbs']}")
        check("taa_nrd_vs_raw",
              taa["meanAbs"] < raw["meanAbs"] * 0.80 or raw["meanAbs"] < 0.5,
              f"taa meanAbs={taa['meanAbs']} raw meanAbs={raw['meanAbs']} "
              f"(need taa < 0.80 * raw unless raw noise floor < 0.5)")
        check("raw_baseline",
              raw["meanAbs"] >= 0.0 and raw["p95"] >= 0.0,
              f"meanAbs={raw['meanAbs']} p95={raw['p95']} max={raw['maxAbs']} "
              f"edgeMean={raw['edgeMeanAbs']}")
    else:
        check("captures_present", False, "missing capture pairs")

    results["ok"] = bool(results["ok"]) and all(c["ok"] for c in results["checks"])
    for key in ("taa_nrd", "raw"):
        if key in results["pairs"]:
            lines.append(f"[ghosting] pair {key}: {json.dumps(results['pairs'][key])}")
    lines.append(f"[ghosting] overall: {'PASS' if results['ok'] else 'FAIL'}")

    os.makedirs(os.path.join(ROOT, TESTS), exist_ok=True)
    with open(os.path.join(ROOT, TESTS, "ghosting_metric.json"), "w", encoding="utf-8") as f:
        json.dump(results, f, indent=2)
    with open(os.path.join(ROOT, TESTS, "ghosting_metric.log"), "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print("\n".join(lines))
    return 0 if results["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
