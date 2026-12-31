"""Build compact animated GIF previews from rendered clip frames.

Usage: python tools/make_anim_gifs.py <out.gif> <size> <fps> <clip_dir> [<clip_dir> ...]
Each clip directory must contain frame_*.png files.
"""
import glob
import os
import sys

from PIL import Image

out, size, fps = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
clip_dirs = sys.argv[4:]
frames = []
step = max(1, round(24 / float(fps)))
for d in clip_dirs:
    files = sorted(glob.glob(os.path.join(d, "frame_*.png")))
    if not files:
        print("missing frames in", d)
        continue
    for f in files[::step]:
        frames.append(Image.open(f).convert("RGB").resize((size, size), Image.LANCZOS))
if not frames:
    raise SystemExit("no frames")
gif_frames = [f.convert("P", palette=Image.ADAPTIVE, colors=128) for f in frames]
gif_frames[0].save(out, save_all=True, append_images=gif_frames[1:],
                   duration=int(1000 / fps), loop=0, optimize=True)
print("wrote", out, "frames", len(gif_frames), "size", os.path.getsize(out) // 1024, "KB")
