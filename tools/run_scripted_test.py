#!/usr/bin/env python3
"""Scripted test runner for vk_triangle.

Loads a JSON scenario, launches the engine with recorded scripted inputs,
captures a screenshot, checks expected/rejected log markers, and exits 0/1.

Usage:
  python tools/run_scripted_test.py tools/tests/walk_terrain_carve.json
  python tools/run_scripted_test.py tools/tests/*.json
"""
import argparse
import json
import os
import re
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_ENGINE = "build/windows-x64-release/vk_triangle.exe"

# Markers that always fail a scenario unless it opts out with "allowErrors": true.
# Vulkan validation output and load/integrity failures must never pass silently.
DEFAULT_FORBIDDEN = [
    "VUID-",
    "[ERROR: Validation]",
    "Validation Error",
    "Validation Warning",
    "failed to load",
    "tamper check failed",
    "device lost",
    "FAIL",
]


def resolve(path):
    return path if os.path.isabs(path) else os.path.join(ROOT, path)


def check_numeric_assertions(data, log_text):
    """Evaluate a scenario's "numeric" thresholds against regex captures.

    Each entry is {"label": str, "regex": str (one capture group),
    "min": float?, "max": float?}. Bounds are inclusive. Returns
    (failures, readings) where readings are "label=value ok|FAIL" strings.
    """
    failures = []
    readings = []
    for item in data.get("numeric", []):
        if not isinstance(item, dict):
            failures.append(f"numeric entry is not an object: {item!r}")
            continue
        label = str(item.get("label") or item.get("regex") or "numeric")
        pattern = item.get("regex")
        if not pattern:
            failures.append(f"numeric {label}: missing regex")
            continue
        match = re.search(pattern, log_text, re.MULTILINE)
        if match is None:
            failures.append(f"numeric {label}: regex not found in log: {pattern!r}")
            continue
        raw = match.group(1) if match.groups() else match.group(0)
        try:
            value = float(raw)
        except (TypeError, ValueError):
            failures.append(f"numeric {label}: captured {raw!r} is not a number")
            continue
        lo = item.get("min")
        hi = item.get("max")
        ok = True
        if lo is None and hi is None:
            failures.append(f"numeric {label}: needs min and/or max")
            ok = False
        if lo is not None and value < float(lo):
            failures.append(f"numeric {label}: {value:g} < min {float(lo):g}")
            ok = False
        if hi is not None and value > float(hi):
            failures.append(f"numeric {label}: {value:g} > max {float(hi):g}")
            ok = False
        readings.append(f"{label}={value:g}({'ok' if ok else 'FAIL'})")
    return failures, readings


def numeric_self_test():
    log = ("[meshlet] GPU profile over 180 frames: total 15.525 ms/frame p50 15.556 "
           "p95 16.470 max 17.556 ms (frame 1) steady max(>5) 16.732 ms (frame 50)\n")
    good = {"numeric": [
        {"label": "avg", "regex": r"GPU profile over \d+ frames: total ([0-9.]+) ms/frame", "max": 16.6},
        {"label": "p95", "regex": r"GPU profile over \d+ frames:.* p95 ([0-9.]+) max", "max": 16.6},
        {"label": "max", "regex": r"GPU profile over \d+ frames:.* max ([0-9.]+) ms \(frame", "max": 25.0},
        {"label": "min_ok", "regex": r"total ([0-9.]+) ms/frame", "min": 1.0},
    ]}
    bad = {"numeric": [
        {"label": "avg_too_high", "regex": r"total ([0-9.]+) ms/frame", "max": 10.0},
        {"label": "missing", "regex": r"does-not-exist ([0-9.]+)", "max": 1.0},
        {"label": "not_number", "regex": r"frames: (total) ", "max": 1.0},
        {"label": "no_bounds", "regex": r"p50 ([0-9.]+)"},
    ]}
    good_failures, good_readings = check_numeric_assertions(good, log)
    bad_failures, _ = check_numeric_assertions(bad, log)
    ok = not good_failures and len(good_readings) == 4 and len(bad_failures) == 4
    print(f"[runner-selftest] numeric good_failures={len(good_failures)} "
          f"bad_failures={len(bad_failures)} readings={len(good_readings)} -> "
          f"{'PASS' if ok else 'FAIL'}")
    for line in good_failures + bad_failures:
        print("  - " + line)
    return ok


def build_args(data):
    # Optional override so an agent can run scenarios on an isolated build without
    # editing every scenario JSON (VK_TRIANGLE_TEST_ENGINE=build/<dir>/vk_triangle.exe).
    engine = resolve(os.environ.get("VK_TRIANGLE_TEST_ENGINE") or data.get("engine", DEFAULT_ENGINE))
    args = [engine]
    def add(flag, value):
        args.extend([flag, str(value)])
    add("--scene", data.get("scene", "sandbox"))
    run_seconds = data.get("runSeconds")
    if run_seconds is not None:
        # Visible-window interactive run. --frames forces a hidden window, and
        # a hidden or unfocused window cannot present DLSS-G interpolated frames.
        add("--run-seconds", run_seconds)
    else:
        add("--frames", data.get("frames", 40))
    add("--width", data.get("width", 640))
    add("--height", data.get("height", 360))
    add("--max-tex-size", data.get("maxTexSize", 512))
    optics = data.get("optics")
    if isinstance(optics, dict) and optics:
        add("--optics", ",".join(f"{k}={v}" for k, v in optics.items()))
    elif isinstance(optics, str) and optics:
        add("--optics", optics)
    if data.get("eye"):
        add("--eye", data["eye"])
    if data.get("look"):
        add("--look", data["look"])
    if data.get("scriptHotkeys"):
        add("--script-hotkeys", data["scriptHotkeys"])
    if data.get("screenshot"):
        add("--screenshot", data["screenshot"])
    for extra in data.get("extraArgs", []):
        args.append(str(extra))
    return engine, args


def run_scenario(path):
    with open(path, "r", encoding="utf-8") as f:
        data = json.load(f)
    name = data.get("name") or os.path.splitext(os.path.basename(path))[0]
    engine, args = build_args(data)
    if not os.path.exists(engine):
        print(f"FAIL {name}: engine not found: {engine}")
        return False
    log_dir = os.path.join(ROOT, "build", "tests")
    os.makedirs(log_dir, exist_ok=True)
    log_path = os.path.join(log_dir, f"{name}.log")
    shot = data.get("screenshot")
    shot_path = resolve(shot) if shot else None
    if shot_path:
        os.makedirs(os.path.dirname(shot_path), exist_ok=True)
        if os.path.exists(shot_path):
            try:
                os.remove(shot_path)
            except OSError:
                pass
    timeout = float(data.get("timeoutSeconds", 300))
    env = os.environ.copy()
    # Every scripted launch is muted: never open a real audio output device.
    env.setdefault("SDL_AUDIODRIVER", "dummy")
    for key, value in (data.get("env") or {}).items():
        env[str(key)] = str(value)
    start = time.time()
    try:
        with open(log_path, "w", encoding="utf-8", errors="replace") as logf:
            logf.write("CMD " + " ".join(args) + "\n")
            logf.flush()
            proc = subprocess.run(args, cwd=ROOT, stdout=logf, stderr=subprocess.STDOUT,
                                  timeout=timeout, env=env)
        rc = proc.returncode
    except subprocess.TimeoutExpired:
        print(f"FAIL {name}: timed out after {timeout:.0f}s")
        return False
    elapsed = time.time() - start
    with open(log_path, "r", encoding="utf-8", errors="replace") as f:
        log_text = f.read()
    failures = []
    if rc != 0:
        failures.append(f"exit code {rc}")
    for needle in data.get("expect", []):
        if needle not in log_text:
            failures.append(f"missing expected: {needle!r}")
    for pattern in data.get("expectRegex", []):
        if re.search(pattern, log_text, re.MULTILINE) is None:
            failures.append(f"missing expected regex: {pattern!r}")
    rejects = list(data.get("reject", []))
    if not data.get("allowErrors", False):
        for needle in DEFAULT_FORBIDDEN:
            if needle not in rejects:
                rejects.append(needle)
    for needle in rejects:
        if needle in log_text:
            failures.append(f"forbidden text present: {needle!r}")
    for pattern in data.get("rejectRegex", []):
        match = re.search(pattern, log_text, re.MULTILINE)
        if match is not None:
            failures.append(f"forbidden regex matched: {pattern!r} -> {match.group(0)!r}")
    if data.get("requireValidation", False) and "validation layers: ON" not in log_text:
        failures.append("validation layers were not enabled")
    numeric_failures, numeric_readings = check_numeric_assertions(data, log_text)
    failures.extend(numeric_failures)
    if numeric_readings:
        print(f"[numeric] {name}: " + " ".join(numeric_readings))
    if shot_path:
        if not os.path.exists(shot_path):
            failures.append(f"screenshot missing: {shot_path}")
        elif os.path.getsize(shot_path) == 0:
            failures.append(f"screenshot empty: {shot_path}")
        else:
            try:
                from PIL import Image, ImageStat
                with Image.open(shot_path) as im:
                    rgb = im.convert("RGB")
                    exp_w = int(data.get("screenshotWidth", data.get("width", 640)))
                    exp_h = int(data.get("screenshotHeight", data.get("height", 360)))
                    if rgb.size != (exp_w, exp_h):
                        failures.append(f"screenshot size {rgb.size} != expected {(exp_w, exp_h)}")
                    luma = ImageStat.Stat(rgb.convert("L"))
                    mean = luma.mean[0]
                    std = luma.stddev[0]
                    min_mean = float(data.get("minMeanLuma", 1.0))
                    min_std = float(data.get("minStdLuma", 0.5))
                    if mean < min_mean:
                        failures.append(f"screenshot too dark/blank: mean luma {mean:.2f} < {min_mean:.2f}")
                    if std < min_std:
                        failures.append(f"screenshot flat/blank: luma std {std:.2f} < {min_std:.2f}")
                    golden = data.get("golden")
                    if golden:
                        ref_path = resolve(golden)
                        if not os.path.exists(ref_path):
                            failures.append(f"golden reference missing: {golden}")
                        else:
                            import math
                            from PIL import ImageChops
                            with Image.open(ref_path) as gim:
                                grim = gim.convert("RGB")
                            if grim.size != rgb.size:
                                failures.append(f"golden size {grim.size} != screenshot {rgb.size}")
                            else:
                                diff = ImageChops.difference(rgb, grim)
                                dst = ImageStat.Stat(diff)
                                mad = sum(dst.mean) / 3.0
                                rmse = math.sqrt(sum(v * v for v in dst.rms) / 3.0)
                                a = rgb.convert("L").resize((128, 128))
                                b = grim.convert("L").resize((128, 128))
                                pa = list(a.tobytes())
                                pb = list(b.tobytes())
                                n = float(len(pa))
                                ma = sum(pa) / n
                                mb = sum(pb) / n
                                cov = sum((x - ma) * (y - mb) for x, y in zip(pa, pb))
                                va = sum((x - ma) ** 2 for x in pa)
                                vb = sum((y - mb) ** 2 for y in pb)
                                corr = cov / math.sqrt(max(va * vb, 1e-9))
                                max_mad = float(data.get("maxMeanAbsDiff", 3.0))
                                max_rmse = float(data.get("maxRmse", 8.0))
                                min_corr = float(data.get("minLumaCorr", 0.97))
                                print(f"[golden] {name}: mad={mad:.3f} (<= {max_mad}) "
                                      f"rmse={rmse:.3f} (<= {max_rmse}) corr={corr:.4f} (>= {min_corr})")
                                if mad > max_mad:
                                    failures.append(f"golden mean abs diff {mad:.3f} > {max_mad}")
                                if rmse > max_rmse:
                                    failures.append(f"golden rmse {rmse:.3f} > {max_rmse}")
                                if corr < min_corr:
                                    failures.append(f"golden luma correlation {corr:.4f} < {min_corr}")
            except ImportError:
                print(f"WARN {name}: Pillow not installed, skipping pixel checks")
    if failures:
        print(f"FAIL {name} ({elapsed:.1f}s) log={log_path}")
        for item in failures:
            print("  - " + item)
        return False
    print(f"PASS {name} ({elapsed:.1f}s) log={log_path}"
          + (f" capture={shot}" if shot else ""))
    return True


def main():
    ap = argparse.ArgumentParser(description="Run vk_triangle scripted test scenarios")
    ap.add_argument("scenarios", nargs="*", help="scenario JSON files")
    ap.add_argument("--self-test", action="store_true", help="run the numeric assertion self-test")
    args = ap.parse_args()
    if args.self_test:
        return 0 if numeric_self_test() else 1
    if not args.scenarios:
        ap.error("at least one scenario JSON file is required")
    ok = True
    for scene in args.scenarios:
        ok = run_scenario(scene) and ok
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
