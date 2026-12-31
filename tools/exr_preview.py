"""Small PNG previews for EXR maps (Pillow cannot read EXR), rendered via Blender.

Usage:
  blender --background --factory-startup --python tools/exr_preview.py -- <out_dir> <a.exr> [b.exr ...]

Writes <out_dir>/<parent folder name>/<stem>.png at most 1024 px on the long edge.
16-bit masks stay untouched; wide-range data (displacement) is percentile
stretched so the structure is visible. Values are read as Non-Color and written
with a tiny built-in PNG encoder (no colour management applied).
"""
import os
import struct
import sys
import zlib

import bpy  # pyright: ignore[reportMissingImports]
import numpy as np  # pyright: ignore[reportMissingImports]

MAX = int(os.environ.get("EXR_PREVIEW_MAX", "1024"))


def write_png(path: str, rgb: np.ndarray) -> None:
    h, w, _ = rgb.shape
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw += rgb[y].tobytes()

    def chunk(tag: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", ihdr))
        f.write(chunk(b"IDAT", zlib.compress(bytes(raw), 6)))
        f.write(chunk(b"IEND", b""))


def convert(src: str, out_dir: str) -> None:
    bpy.ops.wm.read_factory_settings(use_empty=True)
    img = bpy.data.images.load(src)
    img.colorspace_settings.name = "Non-Color"
    w, h = img.size
    if max(w, h) > MAX:
        k = MAX / float(max(w, h))
        img.scale(max(1, int(round(w * k))), max(1, int(round(h * k))))
    sw, sh = img.size
    ch = img.channels
    buf = np.empty(sw * sh * ch, dtype=np.float32)
    img.pixels.foreach_get(buf)
    arr = buf.reshape(sh, sw, ch)[::-1]
    rgb = arr[:, :, :3] if ch >= 3 else np.repeat(arr[:, :, :1], 3, axis=2)
    sample = rgb[::4, ::4, :]
    lo, hi = (float(v) for v in np.percentile(sample, [1, 99]))
    if lo < -0.01 or hi > 1.01 or hi < 0.6:
        rgb = np.clip((rgb - lo) / max(hi - lo, 1e-6), 0.0, 1.0)
    out = np.clip(rgb * 255.0 + 0.5, 0, 255).astype(np.uint8)
    pack = os.path.basename(os.path.dirname(os.path.abspath(src)))
    sub = os.path.join(out_dir, pack)
    os.makedirs(sub, exist_ok=True)
    dst = os.path.join(sub, os.path.splitext(os.path.basename(src))[0] + ".png")
    write_png(dst, out)
    print(f"[exr] {src} {w}x{h} range {lo:.3f}..{hi:.3f} -> {dst}", flush=True)


def main() -> None:
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    if len(argv) < 2:
        raise SystemExit("usage: exr_preview.py -- <out_dir> <files...>")
    out_dir = os.path.abspath(argv[0])
    for src in argv[1:]:
        convert(src, out_dir)


main()
