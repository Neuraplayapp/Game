#!/usr/bin/env python3
"""Local CI gate for vk_triangle (audit X-3).

Builds Release + Debug, runs scripted scenarios through tools/run_scripted_test.py,
and fails on any scenario failure, VUID/validation marker, load failure or
`-> FAIL` budget line in the logs. Writes build/tests/ci_summary.json with the
timestamp, build logs and per-scenario results.

Usage:
  python tools/ci_check.py --self-test
  python tools/ci_check.py --skip-build
  python tools/ci_check.py --skip-build --filter gameplay_audio
"""
import argparse
import datetime
import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TESTS = ROOT / "tools" / "tests"
LOG_DIR = ROOT / "build" / "tests"
FORBIDDEN = ["VUID-", "Validation Error", "failed to load", "tamper check failed", "-> FAIL"]
EXCLUDE_SUFFIXES = (".scene.json", "scene.json")


def scenario_files(filters):
    files = []
    for path in sorted(TESTS.glob("*.json")):
        name = path.name
        if name.endswith(".scene.json") or name.endswith("_scene.json"):
            continue
        try:
            data = json.loads(path.read_text(encoding="utf-8"))
        except Exception:
            continue
        if "scene" not in data or "frames" not in data:
            continue
        if filters and not any(needle in name for needle in filters):
            continue
        files.append(path)
    return files


def scan_log(text):
    found = []
    for marker in FORBIDDEN:
        if marker in text:
            found.append(marker)
    return found


def self_test():
    good = "PASS phase2_beam_fracture (33.0s) log=x\n[warm] first break kit cpu 2.00 ms (budget 25 ms) -> PASS\n"
    bad = "PASS thing\n[warm] first break kit cpu 52.41 ms (budget 45 ms) -> FAIL\nVUID-vkCmdDraw-None-0000\n"
    ok = scan_log(good) == [] and "-> FAIL" in scan_log(bad) and "VUID-" in scan_log(bad)
    print(f"[ci] scan self-test: good={int(scan_log(good) == [])} "
          f"bad_fail={'-> FAIL' in scan_log(bad)} bad_vuid={'VUID-' in scan_log(bad)} "
          f"-> {'PASS' if ok else 'FAIL'}")
    return ok


def run_build(preset, log_name):
    log_path = LOG_DIR / log_name
    LOG_DIR.mkdir(parents=True, exist_ok=True)
    with log_path.open("w", encoding="utf-8", errors="replace") as logf:
        proc = subprocess.run(["cmake", "--build", "--preset", preset], cwd=ROOT,
                              stdout=logf, stderr=subprocess.STDOUT)
    return proc.returncode == 0, log_path.relative_to(ROOT).as_posix()


def main():
    ap = argparse.ArgumentParser(description="Local CI gate")
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--skip-build", action="store_true")
    ap.add_argument("--filter", action="append", default=[],
                    help="only run scenarios whose filename contains this text")
    ap.add_argument("--debug", action="store_true", help="also build the Debug preset")
    args = ap.parse_args()
    if args.self_test:
        return 0 if self_test() else 1

    summary = {
        "time": datetime.datetime.now().isoformat(timespec="seconds"),
        "builds": {},
        "scenarios": [],
        "ok": True,
    }
    if not args.skip_build:
        for preset, log_name in (("windows-x64-release", "ci_build_release.log"),
                                 ("windows-x64-debug", "ci_build_debug.log")):
            if preset.endswith("debug") and not args.debug:
                continue
            ok, rel = run_build(preset, log_name)
            summary["builds"][preset] = {"ok": ok, "log": rel}
            if not ok:
                summary["ok"] = False
            print(f"[ci] build {preset}: {'PASS' if ok else 'FAIL'} log={rel}")

    sys.path.insert(0, str(ROOT / "tools"))
    import run_scripted_test as runner  # noqa: E402

    files = scenario_files(args.filter)
    if not files:
        print("[ci] no scenarios matched")
        summary["ok"] = False
    for path in files:
        ok = runner.run_scenario(str(path))
        log_path = LOG_DIR / (json.loads(path.read_text(encoding="utf-8")).get("name", path.stem) + ".log")
        markers = []
        if log_path.exists():
            markers = scan_log(log_path.read_text(encoding="utf-8", errors="replace"))
        passed = ok and not markers
        summary["scenarios"].append({
            "scenario": path.name,
            "ok": passed,
            "markers": markers,
            "log": log_path.relative_to(ROOT).as_posix() if log_path.exists() else None,
        })
        if not passed:
            summary["ok"] = False
            if markers:
                print(f"[ci] {path.name}: forbidden markers {markers}")

    out = LOG_DIR / "ci_summary.json"
    out.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(f"[ci] summary: scenarios={len(summary['scenarios'])} "
          f"failed={sum(1 for s in summary['scenarios'] if not s['ok'])} "
          f"-> {'PASS' if summary['ok'] else 'FAIL'} ({out.relative_to(ROOT).as_posix()})")
    return 0 if summary["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
