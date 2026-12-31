#!/usr/bin/env python3
"""Quality-mode benchmark and automatic pick.

Runs the wet courtyard scene once per quality mode, reads the engine's GPU
profile total ms/frame, and picks the highest quality mode that stays within
the target frame budget. Writes build/tests/quality_benchmark.json.

Usage:
  python tools/quality_benchmark.py [--target-ms 16.6] [--frames 36]
"""
import argparse
import json
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_ENGINE = "build/windows-x64-release/vk_triangle.exe"
MODES = ["low", "medium", "high", "ultra"]


def run_mode(engine, mode, frames, width, height, max_tex, out_dir, log_prefix, screenshot_dir=None):
    log_path = os.path.join(out_dir, f"{log_prefix}_{mode}.log")
    args = [
        engine,
        "--scene", "sandbox",
        "--scene-file", "tools/tests/phase4_reflections.scene.json",
        "--frames", str(frames),
        "--width", str(width),
        "--height", str(height),
        "--max-tex-size", str(max_tex),
        "--optics", "launcherEnabled=False,playerMode=fly,showViewmodel=False,dlssPreset=off",
        "--quality", mode,
        "--bloom", "on",
        "--wetness", "1.0",
        "--puddle-amount", "0.6",
        "--eye", "30.6,1.15,36.2",
        "--look", "30.6,0.7,28",
    ]
    shot = None
    if screenshot_dir:
        os.makedirs(os.path.join(ROOT, screenshot_dir), exist_ok=True)
        shot = os.path.join(screenshot_dir, f"phase4_quality_{mode}_{width}x{height}.png")
        args.extend(["--screenshot", shot])
    env = os.environ.copy()
    with open(log_path, "w", encoding="utf-8", errors="replace") as logf:
        logf.write("CMD " + " ".join(args) + "\n")
        logf.flush()
        proc = subprocess.run(args, cwd=ROOT, stdout=logf, stderr=subprocess.STDOUT,
                              timeout=300, env=env)
    text = open(log_path, encoding="utf-8", errors="replace").read()
    m = re.search(r"GPU profile over \d+ frames: total ([0-9.]+) ms/frame", text)
    total = float(m.group(1)) if m else None
    ok = proc.returncode == 0 and total is not None and "VUID" not in text and "-> FAIL" not in text
    return {"mode": mode, "exitCode": proc.returncode, "totalMs": total, "ok": ok,
            "screenshot": shot,
            "log": os.path.relpath(log_path, ROOT).replace("\\", "/")}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=DEFAULT_ENGINE)
    ap.add_argument("--frames", type=int, default=36)
    ap.add_argument("--width", type=int, default=640)
    ap.add_argument("--height", type=int, default=360)
    ap.add_argument("--max-tex-size", type=int, default=512)
    ap.add_argument("--target-ms", type=float, default=16.6)
    ap.add_argument("--modes", default=",".join(MODES))
    ap.add_argument("--out", default="build/tests/quality_benchmark.json")
    ap.add_argument("--log-prefix", default="quality_benchmark")
    ap.add_argument("--screenshot-dir", default=None)
    args = ap.parse_args()
    engine = args.engine if os.path.isabs(args.engine) else os.path.join(ROOT, args.engine)
    if not os.path.exists(engine):
        print(f"FAIL: engine not found: {engine}")
        return 1
    out_dir = os.path.join(ROOT, "build", "tests")
    os.makedirs(out_dir, exist_ok=True)
    modes = [m.strip() for m in args.modes.split(",") if m.strip()]
    results = []
    for mode in modes:
        r = run_mode(engine, mode, args.frames, args.width, args.height, args.max_tex_size, out_dir,
                     args.log_prefix, args.screenshot_dir)
        results.append(r)
        ms = f"{r['totalMs']:.3f}" if r["totalMs"] is not None else "n/a"
        print(f"[benchmark] {mode:6s} total={ms} ms/frame ok={r['ok']}")
    chosen = None
    for r in results:
        if r["ok"] and r["totalMs"] is not None and r["totalMs"] <= args.target_ms:
            chosen = r["mode"]
    summary = {
        "resolution": [args.width, args.height],
        "frames": args.frames,
        "targetMs": args.target_ms,
        "results": results,
        "chosen": chosen,
        "passed": chosen is not None,
    }
    out_json = args.out if os.path.isabs(args.out) else os.path.join(ROOT, args.out)
    os.makedirs(os.path.dirname(out_json), exist_ok=True)
    with open(out_json, "w", encoding="utf-8") as f:
        json.dump(summary, f, indent=2)
    print(f"[benchmark] chosen={chosen or 'none'} target={args.target_ms} ms -> "
          f"{'PASS' if chosen else 'FAIL'} ({os.path.relpath(out_json, ROOT)})")
    return 0 if chosen else 1


if __name__ == "__main__":
    sys.exit(main())
