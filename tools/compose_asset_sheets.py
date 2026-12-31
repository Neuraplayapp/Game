#!/usr/bin/env python3
"""Compose 2x2 preview sheets from the four per-view renders of every asset.

Scans <root>/<group>/<name>/<name>_{front,quarter,side,back}.png and writes
<name>_preview.png (1024x1024) beside them.  PIL only.
"""
import argparse
from pathlib import Path

from PIL import Image

VIEWS = ("front", "quarter", "side", "back")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("root", nargs="?", default="D:/ASSETS/trellis_assets")
    ap.add_argument("--tile", type=int, default=512)
    args = ap.parse_args()
    root = Path(args.root)
    made = 0
    dirs = [p for p in root.glob("*") if p.is_dir()] + [p for p in root.glob("*/*") if p.is_dir()]
    for d in sorted(set(dirs)):
        name = d.name
        views = [d / f"{name}_{v}.png" for v in VIEWS]
        if not all(v.exists() for v in views):
            continue
        tile = args.tile
        sheet = Image.new("RGB", (tile * 2, tile * 2), (20, 20, 22))
        for i, v in enumerate(views):
            im = Image.open(v).convert("RGB").resize((tile, tile), Image.Resampling.LANCZOS)
            sheet.paste(im, ((i % 2) * tile, (i // 2) * tile))
        out = d / f"{name}_preview.png"
        sheet.save(out)
        made += 1
        print(f"[compose] {out}")
    print(f"[compose] {made} preview sheet(s)")


if __name__ == "__main__":
    main()
