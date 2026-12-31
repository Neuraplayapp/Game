#!/usr/bin/env python3
"""Compose labelled contact sheets for the TRELLIS asset drop (PIL only).

Usage (inside the TRELLIS venv):
  python tools/trellis_sheet.py refs   <out_root> <sheet.png> [--cols 7] [--cell 256] [--only filter]
  python tools/trellis_sheet.py assets <out_root> <sheet.png> [--cols 5] [--cell 384] [--only filter]
  python tools/trellis_sheet.py groups <out_root>

refs:   <out_root>/refs/<name>.png for every job (ordered by job["order"]).
assets: <out_root>/<group>/<name>/<name>_preview.png (first missing is skipped).
groups: writes <out_root>/<group>/_sheet.png per group (preview images, 4 columns).
--only takes a comma-separated list of group names or name prefixes.
"""
import argparse
import json
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent


def load_jobs():
    return sorted(json.loads((ROOT / "tools" / "trellis_jobs.json").read_text(encoding="utf-8")),
                  key=lambda j: j.get("order", 9999))


def font(size):
    try:
        return ImageFont.truetype("C:/Windows/Fonts/consola.ttf", size)
    except Exception:
        return ImageFont.load_default()


def make_sheet(entries, out_path, cols, cell, label_h=34):
    entries = [(lbl, p) for lbl, p in entries if Path(p).exists()]
    if not entries:
        print(f"[sheet] nothing to draw for {out_path}")
        return 0
    rows = (len(entries) + cols - 1) // cols
    bg = (24, 24, 26)
    sheet = Image.new("RGB", (cols * cell, rows * (cell + label_h)), bg)
    draw = ImageDraw.Draw(sheet)
    f = font(max(11, cell // 22))
    for i, (lbl, p) in enumerate(entries):
        x = (i % cols) * cell
        y = (i // cols) * (cell + label_h)
        try:
            im = Image.open(p).convert("RGB")
            im.thumbnail((cell, cell), Image.Resampling.LANCZOS)
            sheet.paste(im, (x + (cell - im.width) // 2, y + (cell - im.height) // 2))
        except Exception as exc:
            draw.text((x + 6, y + 6), f"ERR {exc}"[:40], fill=(255, 80, 80), font=f)
        draw.text((x + 4, y + cell + 4), lbl, fill=(230, 230, 230), font=f)
    out_path = Path(out_path)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(out_path)
    print(f"[sheet] {len(entries)} entries -> {out_path} ({sheet.width}x{sheet.height})")
    return len(entries)


def filter_jobs(jobs, only):
    if not only:
        return jobs
    parts = [s.strip() for s in only.split(",") if s.strip()]
    out = []
    for j in jobs:
        for p in parts:
            if j["group"].startswith(p) or j["name"].startswith(p) or j["group"] == p:
                out.append(j)
                break
    return out


def entry_for_refs(out_root, job, cell=256):
    return job["name"], out_root / "refs" / f"{job['name']}.png"


def entry_for_assets(out_root, job, cell=384):
    d = out_root / job["group"] / job["name"]
    for cand in (d / f"{job['name']}_preview.png", d / f"{job['name']}_quarter.png", d / "preview.png"):
        if cand.exists():
            return job["name"], cand
    return job["name"], d / f"{job['name']}_preview.png"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("mode", choices=["refs", "assets", "groups"])
    ap.add_argument("out_root", nargs="?", default="D:/ASSETS/trellis_assets")
    ap.add_argument("out_png", nargs="?", default="")
    ap.add_argument("--cols", type=int, default=0)
    ap.add_argument("--cell", type=int, default=0)
    ap.add_argument("--only", default="")
    args = ap.parse_args()

    out_root = Path(args.out_root)
    jobs = filter_jobs(load_jobs(), args.only)

    if args.mode == "refs":
        cols = args.cols or 7
        cell = args.cell or 256
        make_sheet([entry_for_refs(out_root, j) for j in jobs], Path(args.out_png), cols, cell)
    elif args.mode == "assets":
        cols = args.cols or 5
        cell = args.cell or 384
        make_sheet([entry_for_assets(out_root, j) for j in jobs], Path(args.out_png), cols, cell)
    elif args.mode == "groups":
        groups = []
        for j in jobs:
            if j["group"] not in groups:
                groups.append(j["group"])
        for g in groups:
            gj = [j for j in jobs if j["group"] == g]
            make_sheet([entry_for_assets(out_root, j) for j in gj],
                       out_root / g / "_sheet.png", args.cols or 5, args.cell or 384)


if __name__ == "__main__":
    main()
