#!/usr/bin/env python3
"""Phase 0 baseline: measure load time, GPU frame time and VRAM for map presets.

Writes build/baseline_metrics.md and prints a summary table.
"""
import os
import re
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ENGINE = os.path.join(ROOT, "build", "windows-x64-release", "vk_triangle.exe")

CASES = [
    ("64m", "4,3,4", "32", "0.5"),
    ("256m", "8,3,8", "32", "1.0"),
    ("512m", "8,3,8", "32", "2.0"),
]


def run_case(name, grid, chunk_size, voxel):
    log_path = os.path.join(ROOT, "build", f"baseline_{name}.log")
    args = [
        ENGINE, "--scene", "sandbox", "--frames", "20",
        "--width", "1280", "--height", "720", "--max-tex-size", "1024",
        "--chunk-grid", grid, "--chunk-size", chunk_size, "--voxel-size", voxel,
        "--optics", "launcherEnabled=false,playerMode=fly,dlssPreset=off",
    ]
    start = time.perf_counter()
    with open(log_path, "w", encoding="utf-8", errors="replace") as logf:
        logf.write("CMD " + " ".join(args) + "\n")
        logf.flush()
        try:
            rc = subprocess.run(args, cwd=ROOT, stdout=logf, stderr=subprocess.STDOUT,
                                timeout=1200).returncode
        except subprocess.TimeoutExpired:
            rc = -1
    wall = time.perf_counter() - start
    text = open(log_path, "r", encoding="utf-8", errors="replace").read()
    def grab(pattern, default="n/a"):
        m = re.search(pattern, text)
        return m.group(1) if m else default
    gpu = grab(r"GPU profile over \d+ frames: total ([\d.]+) ms/frame")
    tex_vram = grab(r"unique GPU texture VRAM: ([\d.]+) MiB")
    final_vram = grab(r"\[sandbox\] final:.*?vram=([\d.]+)MB")
    chunks = grab(r"\[sandbox\] final: activeChunks=(\d+/\d+)")
    tris = grab(r"\[sandbox\] final:.*?uniqueTriangles=(\d+)")
    bodies = grab(r"\[sandbox\] final:.*?bodies=(\d+)")
    return {
        "name": name, "rc": rc, "wall_s": wall, "gpu_ms": gpu,
        "tex_vram_mib": tex_vram, "scene_vram_mib": final_vram,
        "active_chunks": chunks, "triangles": tris, "bodies": bodies,
        "log": os.path.relpath(log_path, ROOT),
    }


def main():
    rows = [run_case(*c) for c in CASES]
    lines = [
        "# Phase 0 Baseline Metrics", "",
        "Scene: sandbox starter site; 1280x720; max texture upload 1024; 20 frames; DLSS off; fly mode.", "",
        "| Map | Exit | Wall load+run (s) | GPU ms/frame | Texture VRAM (MiB) | Scene VRAM (MiB) | Active chunks | Triangles | Bodies |",
        "|---|---:|---:|---:|---:|---:|---:|---:|---:|",
    ]
    for r in rows:
        lines.append(
            f"| {r['name']} | {r['rc']} | {r['wall_s']:.1f} | {r['gpu_ms']} | "
            f"{r['tex_vram_mib']} | {r['scene_vram_mib']} | {r['active_chunks']} | "
            f"{r['triangles']} | {r['bodies']} |"
        )
    lines += ["", "Logs: " + ", ".join(f"`{r['log']}`" for r in rows), ""]
    out = os.path.join(ROOT, "build", "baseline_metrics.md")
    with open(out, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))
    print("\n".join(lines))
    return 0 if all(r["rc"] == 0 for r in rows) else 1


if __name__ == "__main__":
    sys.exit(main())
