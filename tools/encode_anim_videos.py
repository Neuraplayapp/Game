"""Assemble Blender preview frames into an MP4 video + a keyframe contact sheet.

Usage:
  python tools/encode_anim_videos.py <frames_root> <out.mp4> <out.png> [fps=24] [cols=4] [per_clip=5]
<frames_root> contains clip folders (NN_Label/frame_%05d.png) from
tools/render_anim_previews.py, rendered in clip order.
"""
import glob
import os
import sys

import av
from PIL import Image

out_mp4, out_png = sys.argv[1], sys.argv[2]
fps = int(sys.argv[3]) if len(sys.argv) > 3 else 24
cols = int(sys.argv[4]) if len(sys.argv) > 4 else 4
per_clip = int(sys.argv[5]) if len(sys.argv) > 5 else 5
roots = sys.argv[6:]

clip_dirs = []
for root in roots:
    clip_dirs += sorted(d for d in glob.glob(os.path.join(root, "*")) if os.path.isdir(d))
clips = []
for d in clip_dirs:
    frames = sorted(glob.glob(os.path.join(d, "frame_*.png")))
    if frames:
        clips.append((os.path.basename(d), frames))
print("clips", [(n, len(f)) for n, f in clips])

# ---- MP4 ----
first = Image.open(clips[0][1][0]).convert("RGB")
w, h = first.size
codec = None
for name in ("libx264", "h264", "mpeg4", "libopenh264"):
    try:
        c = av.CodecContext.create(name, "w")
        codec = name
        break
    except Exception:
        continue
print("codec", codec)
container = av.open(out_mp4, "w")
stream = container.add_stream(codec, rate=fps)
stream.width, stream.height = w, h
stream.pix_fmt = "yuv420p"
if codec == "libx264":
    stream.options = {"crf": "23", "preset": "medium"}
frame_count = 0
for name, frames in clips:
    for f in frames:
        img = Image.open(f).convert("RGB")
        vf = av.VideoFrame.from_image(img)
        for pkt in stream.encode(vf):
            container.mux(pkt)
        frame_count += 1
for pkt in stream.encode():
    container.mux(pkt)
container.close()
print("wrote", out_mp4, "frames", frame_count, "fps", fps,
      "duration", round(frame_count / float(fps), 2), "s")

# ---- Contact sheet: per_clip evenly spaced frames per clip ----
pick = []
for name, frames in clips:
    n = len(frames)
    k = min(per_clip, n)
    idxs = [int(round(i * (n - 1) / max(k - 1, 1))) for i in range(k)]
    for i in idxs:
        pick.append((name, frames[i]))
thumb_w, thumb_h = 256, 256
rows = (len(pick) + cols - 1) // cols
sheet = Image.new("RGB", (cols * thumb_w, rows * thumb_h), (20, 20, 24))
for i, (name, path) in enumerate(pick):
    im = Image.open(path).convert("RGB").resize((thumb_w, thumb_h))
    sheet.paste(im, ((i % cols) * thumb_w, (i // cols) * thumb_h))
sheet.save(out_png)
print("wrote", out_png, sheet.size, "frames", len(pick))
