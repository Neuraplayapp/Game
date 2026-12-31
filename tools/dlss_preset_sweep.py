#!/usr/bin/env python3
"""Track B: DLSS 4.5 preset sweep at output resolution (default 4K).

Runs the engine once per DLSS preset (dlaa, quality, balanced, performance,
ultra), records the resolved internal render extent and GPU profile timings,
captures one frame per preset and compares each frame against the DLAA frame
(PSNR over RGB, SSIM over luma). Writes build/tests/dlss_preset_sweep_<tag>.json.

Usage:
  python tools/dlss_preset_sweep.py --scene sponza --width 3840 --height 2160
"""
import argparse
import json
import math
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_ENGINE = "build/windows-x64-release/vk_triangle.exe"
PRESETS = ["dlaa", "quality", "balanced", "performance", "ultra"]


def luma_ssim(path_a, path_b, block=8):
    import numpy as np
    from PIL import Image
    a = np.asarray(Image.open(path_a).convert("L"), dtype=np.float64)
    b = np.asarray(Image.open(path_b).convert("L"), dtype=np.float64)
    if a.shape != b.shape:
        raise ValueError(f"size mismatch {a.shape} vs {b.shape}")
    bh = (a.shape[0] // block) * block
    bw = (a.shape[1] // block) * block
    bx = a[:bh, :bw].reshape(bh // block, block, bw // block, block).transpose(0, 2, 1, 3).reshape(-1, block * block)
    by = b[:bh, :bw].reshape(bh // block, block, bw // block, block).transpose(0, 2, 1, 3).reshape(-1, block * block)
    mu_x = bx.mean(axis=1)
    mu_y = by.mean(axis=1)
    var_x = bx.var(axis=1)
    var_y = by.var(axis=1)
    cov = ((bx - mu_x[:, None]) * (by - mu_y[:, None])).mean(axis=1)
    c1 = (0.01 * 255.0) ** 2
    c2 = (0.03 * 255.0) ** 2
    ssim = ((2 * mu_x * mu_y + c1) * (2 * cov + c2)) / ((mu_x ** 2 + mu_y ** 2 + c1) * (var_x + var_y + c2))
    return float(ssim.mean())


def rgb_psnr(path_a, path_b):
    import numpy as np
    from PIL import Image
    a = np.asarray(Image.open(path_a).convert("RGB"), dtype=np.float64)
    b = np.asarray(Image.open(path_b).convert("RGB"), dtype=np.float64)
    mse = float(((a - b) ** 2).mean())
    if mse <= 1e-12:
        return 99.0
    return 10.0 * math.log10((255.0 * 255.0) / mse)


def run_preset(engine, preset, args_ns, out_dir):
    log_path = os.path.join(out_dir, f"{args_ns.prefix}_{preset}.log")
    shot = os.path.join("build", "tests", f"{args_ns.prefix}_{preset}.png")
    shot_abs = os.path.join(ROOT, shot)
    if os.path.exists(shot_abs):
        os.remove(shot_abs)
    cmd = [
        engine,
        "--scene", args_ns.scene,
        "--frames", str(args_ns.frames),
        "--width", str(args_ns.width),
        "--height", str(args_ns.height),
        "--max-tex-size", str(args_ns.max_tex_size),
        "--optics", f"launcherEnabled=False,playerMode=fly,showViewmodel=False,dlssPreset={preset}",
        "--dlss", preset,
        "--screenshot", shot,
    ]
    if args_ns.scene_file:
        cmd.extend(["--scene-file", args_ns.scene_file])
    if args_ns.eye:
        cmd.extend(["--eye", args_ns.eye])
    if args_ns.look:
        cmd.extend(["--look", args_ns.look])
    for extra in args_ns.extra_args or []:
        cmd.append(extra)
    with open(log_path, "w", encoding="utf-8", errors="replace") as logf:
        logf.write("CMD " + " ".join(cmd) + "\n")
        logf.flush()
        proc = subprocess.run(cmd, cwd=ROOT, stdout=logf, stderr=subprocess.STDOUT,
                              timeout=args_ns.timeout)
    text = open(log_path, encoding="utf-8", errors="replace").read()
    m_scale = re.search(r"\[dlss\] render scale: (\d+)x(\d+) -> (\d+)x(\d+)", text)
    if m_scale is None:
        m_scale = re.search(r"DLSS Super Resolution first evaluate ok: (\d+)x(\d+) -> (\d+)x(\d+)", text)
    m_gpu = re.search(
        r"GPU profile over \d+ frames: total ([0-9.]+) ms/frame p50 ([0-9.]+) p95 ([0-9.]+) max ([0-9.]+)",
        text)
    entry = {
        "preset": preset,
        "exitCode": proc.returncode,
        "renderWidth": int(m_scale.group(1)) if m_scale else None,
        "renderHeight": int(m_scale.group(2)) if m_scale else None,
        "outputWidth": int(m_scale.group(3)) if m_scale else None,
        "outputHeight": int(m_scale.group(4)) if m_scale else None,
        "totalMs": float(m_gpu.group(1)) if m_gpu else None,
        "p50Ms": float(m_gpu.group(2)) if m_gpu else None,
        "p95Ms": float(m_gpu.group(3)) if m_gpu else None,
        "maxMs": float(m_gpu.group(4)) if m_gpu else None,
        "vuid": "VUID-" in text,
        "screenshot": shot.replace("\\", "/"),
        "screenshotExists": os.path.exists(shot_abs),
        "log": os.path.relpath(log_path, ROOT).replace("\\", "/"),
    }
    if entry["renderWidth"] and entry["renderHeight"]:
        entry["pixels"] = entry["renderWidth"] * entry["renderHeight"]
    return entry


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=DEFAULT_ENGINE)
    ap.add_argument("--scene", default="sponza")
    ap.add_argument("--scene-file", default=None)
    ap.add_argument("--frames", type=int, default=90)
    ap.add_argument("--width", type=int, default=3840)
    ap.add_argument("--height", type=int, default=2160)
    ap.add_argument("--max-tex-size", type=int, default=2048)
    ap.add_argument("--presets", default=",".join(PRESETS))
    ap.add_argument("--eye", default="8.5,1.65,0")
    ap.add_argument("--look", default="-8.5,1.65,0")
    ap.add_argument("--prefix", default="trackb_dlss_4k")
    ap.add_argument("--out", default="build/tests/dlss_preset_sweep_4k.json")
    ap.add_argument("--timeout", type=float, default=600.0)
    ap.add_argument("--extra-args", nargs="*", default=None)
    args_ns = ap.parse_args()

    engine = args_ns.engine if os.path.isabs(args_ns.engine) else os.path.join(ROOT, args_ns.engine)
    if not os.path.exists(engine):
        print(f"FAIL: engine not found: {engine}")
        return 1
    out_dir = os.path.join(ROOT, "build", "tests")
    os.makedirs(out_dir, exist_ok=True)
    presets = [p.strip() for p in args_ns.presets.split(",") if p.strip()]
    entries = []
    failures = []
    for preset in presets:
        entry = run_preset(engine, preset, args_ns, out_dir)
        if entry["exitCode"] != 0:
            failures.append(f"{preset}: exit {entry['exitCode']}")
        if entry["vuid"]:
            failures.append(f"{preset}: VUID present")
        if not entry["screenshotExists"]:
            failures.append(f"{preset}: screenshot missing")
        if entry["renderWidth"] is None:
            failures.append(f"{preset}: no render scale line")
        if entry["totalMs"] is None:
            failures.append(f"{preset}: no GPU profile line")
        entries.append(entry)
        print(f"[sweep] {preset}: render {entry['renderWidth']}x{entry['renderHeight']} "
              f"total={entry['totalMs']} ms p95={entry['p95Ms']} max={entry['maxMs']}")

    ref = next((e for e in entries if e["preset"] == "dlaa" and e["screenshotExists"]), None)
    if ref is None:
        ref = next((e for e in entries if e["screenshotExists"]), None)
    if ref is not None:
        for e in entries:
            if not e["screenshotExists"]:
                continue
            a = os.path.join(ROOT, ref["screenshot"])
            b = os.path.join(ROOT, e["screenshot"])
            try:
                e["psnrVsRef"] = rgb_psnr(a, b)
                e["ssimVsRef"] = luma_ssim(a, b)
            except Exception as exc:  # noqa: BLE001
                failures.append(f"{e['preset']}: compare failed: {exc}")
        for e in entries:
            if "psnrVsRef" in e:
                print(f"[compare] {e['preset']} vs {ref['preset']}: "
                      f"PSNR={e['psnrVsRef']:.2f} dB SSIM={e['ssimVsRef']:.4f}")

    payload = {
        "scene": args_ns.scene,
        "width": args_ns.width,
        "height": args_ns.height,
        "frames": args_ns.frames,
        "reference": ref["preset"] if ref else None,
        "entries": entries,
        "failures": failures,
    }
    out_path = os.path.join(ROOT, args_ns.out)
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    with open(out_path, "w", encoding="utf-8") as f:
        json.dump(payload, f, indent=2)
    if failures:
        print("FAIL " + args_ns.out)
        for item in failures:
            print("  - " + item)
        return 1
    print(f"PASS {args_ns.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
