#!/usr/bin/env python3
"""Idle-GPU performance gate for the acceptance matrix (audit E-01 / P0-1).

A performance row is only valid when the machine is idle (see
ACCEPTANCE_MATRIX.md: "no other Vulkan app, GPU util below 15% for 10 s, and
record the GPU name"). This tool checks that precondition, runs the row's
scenario files through tools/run_scripted_test.py with the matrix thresholds
injected as "numeric" assertions, prints the readings, writes
build/tests/perf_gate_<row>.json and exits 0 PASS / 1 FAIL / 2 BLOCKED.

Performance rows are deliberately NOT part of tools/ci_check.py: they fail
whenever another engine or compiler is sharing the GPU.

Usage:
  python tools/perf_gate.py --row PERF-4K-N
  python tools/perf_gate.py --row PERF-4K-N --allow-busy
  python tools/perf_gate.py --list
  python tools/perf_gate.py --self-test
"""
import argparse
import datetime
import json
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LOG_DIR = ROOT / "build" / "tests"

# Thresholds mirror the rows in ACCEPTANCE_MATRIX.md.
PROFILE_AVG = r"GPU profile over \d+ frames: total ([0-9.]+) ms/frame"
PROFILE_P95 = r"GPU profile over \d+ frames:.* p95 ([0-9.]+) max"
PROFILE_MAX = r"GPU profile over \d+ frames:.* max ([0-9.]+) ms \(frame"

ROWS = {
    "PERF-4K-N": {
        "resolution": "3840x2160",
        "dlss": "off, GI + NRD + volumetric on",
        "texture_cap": 2048,
        "threshold_note": "avg <= 16.6 ms, p95 <= 16.6 ms, max <= 25 ms",
        "scenarios": [
            {
                "file": "tools/tests/phase4_perf_4k_native.json",
                "label": "sandbox",
                "maxTextureSize": 2048,
            },
            {
                "file": "tools/tests/phase4_perf_4k_sponza.json",
                "label": "sponza",
            },
        ],
    },
}


def thresholds_for(row):
    avg_max, p95_max, max_max = 16.6, 16.6, 25.0
    return (avg_max, p95_max, max_max)


def numeric_entries(row, label):
    avg_max, p95_max, max_max = thresholds_for(row)
    return [
        {"label": f"{row} {label} avg ms", "regex": PROFILE_AVG, "max": avg_max},
        {"label": f"{row} {label} p95 ms", "regex": PROFILE_P95, "max": p95_max},
        {"label": f"{row} {label} max ms", "regex": PROFILE_MAX, "max": max_max},
    ]


def sample_gpu():
    proc = subprocess.run(
        ["nvidia-smi", "--query-gpu=name,utilization.gpu,memory.used",
         "--format=csv,noheader,nounits"],
        capture_output=True, text=True, timeout=20)
    if proc.returncode != 0:
        raise RuntimeError((proc.stderr or proc.stdout).strip() or "nvidia-smi failed")
    rows = [line.strip() for line in proc.stdout.splitlines() if line.strip()]
    if not rows:
        raise RuntimeError("nvidia-smi returned no GPUs")
    name, util, mem = [part.strip() for part in rows[0].split(",")]
    return name, float(util), float(mem)


def other_engine_processes():
    try:
        proc = subprocess.run(
            ["tasklist", "/FI", "IMAGENAME eq vk_triangle.exe", "/FO", "CSV", "/NH"],
            capture_output=True, text=True, timeout=20)
    except OSError:
        return []
    pids = []
    for line in proc.stdout.splitlines():
        if not line.lower().startswith('"vk_triangle.exe"'):
            continue
        parts = [part.strip('"') for part in line.split('","')]
        if len(parts) >= 2:
            pids.append(parts[1])
    return pids


def check_precondition(samples, interval, max_util):
    util_samples = []
    gpu_name = None
    for index in range(samples):
        try:
            gpu_name, util, _mem = sample_gpu()
        except Exception as exc:  # noqa: BLE001 - nvidia-smi missing or failed
            return {
                "ok": False,
                "gpu": gpu_name,
                "utilSamples": util_samples,
                "reason": f"nvidia-smi unavailable: {exc}",
            }
        util_samples.append(util)
        if index + 1 < samples:
            time.sleep(interval)
    over = [u for u in util_samples if u >= max_util]
    ok = not over
    reason = "" if ok else f"GPU util {max(util_samples):g}% >= {max_util:g}%"
    return {"ok": ok, "gpu": gpu_name, "utilSamples": util_samples, "reason": reason}


def build_scenario(row, entry, thresholds):
    path = ROOT / entry["file"]
    data = json.loads(path.read_text(encoding="utf-8"))
    data["name"] = f"perf_gate_{row.lower().replace('-', '_')}_{entry['label']}"
    if "maxTextureSize" in entry:
        data["maxTexSize"] = entry["maxTextureSize"]
    data["numeric"] = thresholds
    LOG_DIR.mkdir(parents=True, exist_ok=True)
    tmp_path = LOG_DIR / f"{data['name']}.scenario.json"
    tmp_path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    return tmp_path, data


def self_test():
    import run_scripted_test as runner  # tools/ is on sys.path via caller
    row = "PERF-4K-N"
    entries = numeric_entries(row, "sandbox")
    log_ok = ("[meshlet] GPU profile over 180 frames: total 15.525 ms/frame p50 15.556 "
              "p95 16.470 max 17.556 ms (frame 1) steady max(>5) 16.732 ms (frame 50)\n")
    log_bad = ("[meshlet] GPU profile over 180 frames: total 17.409 ms/frame p50 17.366 "
               "p95 18.502 max 19.242 ms (frame 1)\n")
    ok_fail, ok_readings = runner.check_numeric_assertions({"numeric": entries}, log_ok)
    bad_fail, bad_readings = runner.check_numeric_assertions({"numeric": entries}, log_bad)
    avg_max, p95_max, max_max = thresholds_for(row)
    config_ok = (avg_max, p95_max, max_max) == (16.6, 16.6, 25.0)
    pass_ok = not ok_fail and len(ok_readings) == 3
    fail_ok = len(bad_fail) == 2 and len(bad_readings) == 3
    ok = config_ok and pass_ok and fail_ok
    print(f"[perf-gate-selftest] thresholds={int(config_ok)} pass_case={int(pass_ok)} "
          f"fail_case={int(fail_ok)} -> {'PASS' if ok else 'FAIL'}")
    print("  good: " + " ".join(ok_readings))
    print("  bad:  " + " ".join(bad_readings))
    return ok


def main():
    ap = argparse.ArgumentParser(description="Idle-GPU acceptance-matrix performance gate")
    ap.add_argument("--row", default="PERF-4K-N", help="matrix row id (see --list)")
    ap.add_argument("--list", action="store_true", help="list supported rows and scenarios")
    ap.add_argument("--allow-busy", action="store_true",
                    help="run even when the idle-GPU precondition is not met (recorded as forced)")
    ap.add_argument("--samples", type=int, default=6, help="util samples (default 6)")
    ap.add_argument("--interval", type=float, default=2.0, help="seconds between samples (default 2)")
    ap.add_argument("--max-util", type=float, default=15.0, help="idle util threshold percent")
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args()

    if args.self_test:
        sys.path.insert(0, str(ROOT / "tools"))
        return 0 if self_test() else 1
    if args.list:
        for row, spec in ROWS.items():
            print(f"{row}: {spec['resolution']}, {spec['dlss']}, tex cap {spec['texture_cap']}, "
                  f"{spec['threshold_note']}")
            for entry in spec["scenarios"]:
                print(f"  {entry['label']}: {entry['file']}")
        return 0
    if args.row not in ROWS:
        print(f"[perf-gate] unknown row {args.row}; use --list")
        return 1
    spec = ROWS[args.row]

    LOG_DIR.mkdir(parents=True, exist_ok=True)
    started = datetime.datetime.now()
    precondition = check_precondition(max(1, args.samples), args.interval, args.max_util)
    other_pids = other_engine_processes()
    busy = (not precondition["ok"]) or bool(other_pids)
    reasons = []
    if not precondition["ok"]:
        reasons.append(precondition["reason"] or "GPU not idle")
    if other_pids:
        reasons.append(f"{len(other_pids)} other vk_triangle process(es) running: {', '.join(other_pids)}")
    print(f"[perf-gate] row={args.row} gpu={precondition['gpu'] or 'unknown'} "
          f"util={precondition['utilSamples']} max_util={args.max_util:g}% "
          f"other_engine_pids={other_pids} idle={int(not busy)}")
    if busy and not args.allow_busy:
        print(f"[perf-gate] BLOCKED: {'; '.join(reasons)} "
              f"(precondition from ACCEPTANCE_MATRIX.md; rerun when idle or pass --allow-busy)")
        summary = {
            "row": args.row,
            "time": started.isoformat(timespec="seconds"),
            "result": "BLOCKED",
            "forced": False,
            "reasons": reasons,
            "gpu": precondition["gpu"],
            "utilSamples": precondition["utilSamples"],
            "otherEnginePids": other_pids,
            "scenarios": [],
        }
        (LOG_DIR / f"perf_gate_{args.row}.json").write_text(
            json.dumps(summary, indent=2) + "\n", encoding="utf-8")
        return 2

    sys.path.insert(0, str(ROOT / "tools"))
    import run_scripted_test as runner  # noqa: E402

    scenarios = []
    all_ok = True
    for entry in spec["scenarios"]:
        entries = numeric_entries(args.row, entry["label"])
        tmp_path, data = build_scenario(args.row, entry, entries)
        ok = runner.run_scenario(str(tmp_path))
        log_path = LOG_DIR / (data["name"] + ".log")
        readings = []
        if log_path.exists():
            text = log_path.read_text(encoding="utf-8", errors="replace")
            _fails, readings = runner.check_numeric_assertions(data, text)
        scenarios.append({
            "label": entry["label"],
            "scenario": entry["file"],
            "name": data["name"],
            "width": data.get("width"),
            "height": data.get("height"),
            "maxTexSize": data.get("maxTexSize"),
            "frames": data.get("frames"),
            "ok": bool(ok),
            "thresholds": entries,
            "readings": readings,
            "log": log_path.relative_to(ROOT).as_posix() if log_path.exists() else None,
        })
        all_ok = all_ok and bool(ok)

    summary = {
        "row": args.row,
        "time": started.isoformat(timespec="seconds"),
        "result": "PASS" if all_ok else "FAIL",
        "forced": bool(busy and args.allow_busy),
        "reasons": reasons,
        "gpu": precondition["gpu"],
        "utilSamples": precondition["utilSamples"],
        "otherEnginePids": other_pids,
        "thresholds": spec["threshold_note"],
        "scenarios": scenarios,
    }
    out_path = LOG_DIR / f"perf_gate_{args.row}.json"
    out_path.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(f"[perf-gate] {args.row} {summary['result']} "
          f"forced={int(summary['forced'])} summary={out_path.relative_to(ROOT).as_posix()}")
    return 0 if all_ok else 1


if __name__ == "__main__":
    sys.exit(main())
