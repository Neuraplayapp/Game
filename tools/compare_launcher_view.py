#!/usr/bin/env python3
"""E17 proof: the launcher preview is the editor view.

Compares the inner preview rectangle of a launcher hub capture against the same
rectangle of a plain editor capture rendered with the same camera and frame
count. The hub panels sit outside the crop; any camera or scene difference
would show up inside it.

Usage:
  python tools/compare_launcher_view.py --hub build/tests/launcher_view_hub.png \
      --editor build/tests/launcher_view_editor.png --rect 180,80,408,210 \
      --log build/tests/phase3_launcher_editor_view_pixels.log

At 640x360 the editor mode bar and its drop shadow overlay y 21..80, so the
default crop starts at y=80 (below the shadow) and stays inside the hub preview
rectangle (173..413, 16..240).
"""
import argparse
import os
import sys

try:
    from PIL import Image, ImageChops, ImageStat
except ImportError:  # pragma: no cover
    print("[launcher-view-pixels] Pillow not installed -> FAIL")
    sys.exit(2)


def parse_rect(text):
    parts = [int(p) for p in text.split(",")]
    if len(parts) != 4:
        raise ValueError("rect must be x0,y0,x1,y1")
    x0, y0, x1, y1 = parts
    if x1 <= x0 or y1 <= y0:
        raise ValueError("rect must have x1>x0 and y1>y0")
    return x0, y0, x1, y1


def main():
    ap = argparse.ArgumentParser(description="Compare launcher preview with the editor view")
    ap.add_argument("--hub", required=True, help="launcher hub capture (panels + preview)")
    ap.add_argument("--editor", required=True, help="editor capture with the same camera")
    ap.add_argument("--rect", default="180,80,408,210", help="inner preview crop x0,y0,x1,y1")
    ap.add_argument("--max-mean-abs", type=float, default=1.5)
    ap.add_argument("--log", default="", help="optional log file to write")
    args = ap.parse_args()

    lines = []
    ok = True
    if not os.path.exists(args.hub):
        lines.append(f"[launcher-view-pixels] hub capture missing: {args.hub} -> FAIL")
        ok = False
    if not os.path.exists(args.editor):
        lines.append(f"[launcher-view-pixels] editor capture missing: {args.editor} -> FAIL")
        ok = False
    if ok:
        with Image.open(args.hub) as him, Image.open(args.editor) as eim:
            hub = him.convert("RGB")
            editor = eim.convert("RGB")
        if hub.size != editor.size:
            lines.append(f"[launcher-view-pixels] size mismatch hub={hub.size} editor={editor.size} -> FAIL")
            ok = False
        else:
            x0, y0, x1, y1 = parse_rect(args.rect)
            if x1 > hub.size[0] or y1 > hub.size[1]:
                lines.append(f"[launcher-view-pixels] rect {args.rect} outside {hub.size} -> FAIL")
                ok = False
            else:
                box = (x0, y0, x1, y1)
                hub_crop = hub.crop(box)
                ed_crop = editor.crop(box)
                diff = ImageChops.difference(hub_crop, ed_crop)
                stats = ImageStat.Stat(diff)
                mean_abs = sum(stats.mean) / 3.0
                max_abs = max(stats.extrema[i][1] for i in range(3))
                scene = ImageStat.Stat(ed_crop.convert("L"))
                scene_mean = scene.mean[0]
                scene_std = scene.stddev[0]
                scene_ok = scene_mean >= 4.0 and scene_std >= 2.0
                pixels = (x1 - x0) * (y1 - y0)
                ok = scene_ok and mean_abs <= args.max_mean_abs
                lines.append(
                    f"[launcher-view-pixels] rect={args.rect} pixels={pixels} "
                    f"scene_mean={scene_mean:.2f} scene_std={scene_std:.2f} "
                    f"mean_abs={mean_abs:.3f} max_abs={max_abs:.0f} "
                    f"(limit {args.max_mean_abs:.2f}) -> {'PASS' if ok else 'FAIL'}")
    text = "\n".join(lines)
    print(text)
    if args.log:
        os.makedirs(os.path.dirname(os.path.abspath(args.log)), exist_ok=True)
        with open(args.log, "w", encoding="utf-8") as f:
            f.write(text + "\n")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
