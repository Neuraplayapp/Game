"""Build POM height maps for the castle keep wall materials from their normal maps.

The keep GLB ships no height maps, so the engine fell back to an albedo-luminance derived
heightfield that turned the small stone-wall texture into chunky raised blobs. These maps use
the normal map itself: smooth stone faces stay high and flat (h ~ 1) while mortar joints and
stone edges (where the normal tilts away from the surface) are recessed, so parallax reads as
masonry joints instead of pillowed stones. The relief depth is kept shallow because the keep
wall UV density is 0.048 UV/m and the global POM depth is 0.048 UV (0.46 m of the 10 m world
tile at full range).

Outputs (1024 px, linear grayscale):
  assets_src/textures/castle_wall/stone_wall_small_height.jpg      ('Castle Wall')
  assets_src/textures/castle_wall/castle_wall_no_rocks_height.jpg  ('Castle Wall No Rocks')

Run: python tools/build_castle_wall_height.py
"""
import os

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, 'build', 'tests', 'castle_tex')
DST = os.path.join(ROOT, 'assets_src', 'textures', 'castle_wall')
PAIRS = (
    ('00_Stone_Wall_Small_Normal_OpenGL.jpg', 'stone_wall_small_height.jpg'),
    ('26_castle_wall_no_rocks_Normal_OpenGL.jpg', 'castle_wall_no_rocks_height.jpg'),
)
SIZE = 1024
GROOVE_DEPTH = 0.18  # mortar joint recess as a fraction of the POM depth range
BLUR_SIGMA = 2.0     # px at 1024: widens the slope mask into a clean joint groove


def gauss_blur(a, sigma):
    h, w = a.shape
    wr = 2.0 * np.pi * np.fft.fftfreq(h)[:, None]
    wc = 2.0 * np.pi * np.fft.fftfreq(w)[None, :]
    k2 = wr * wr + wc * wc
    F = np.fft.fft2(a)
    return np.real(np.fft.ifft2(F * np.exp(-0.5 * k2 * sigma * sigma))).astype(np.float32)


def build_height(nor_path):
    img = Image.open(nor_path).convert('RGB').resize((SIZE, SIZE), Image.LANCZOS)
    nor = np.asarray(img, dtype=np.float32) / 255.0
    nx = nor[:, :, 0] * 2.0 - 1.0
    ny = nor[:, :, 1] * 2.0 - 1.0
    nz = np.maximum(nor[:, :, 2] * 2.0 - 1.0, 0.2)
    n = np.sqrt(nx * nx + ny * ny + nz * nz)
    nz = nz / n
    # Stone faces are flat (nz ~ 1 -> slope 0); bevels, joints and edges tilt (slope > 0).
    slope = gauss_blur(np.clip(1.0 - nz, 0.0, 1.0), BLUR_SIGMA)
    lo = float(np.percentile(slope, 30.0))
    hi = float(np.percentile(slope, 99.0))
    joints = np.clip((slope - lo) / max(hi - lo, 1e-6), 0.0, 1.0)
    # Flat stone faces sit at 1.0 (no parallax offset); joints recess toward 1 - GROOVE_DEPTH.
    return 1.0 - joints * GROOVE_DEPTH, joints


def main():
    os.makedirs(DST, exist_ok=True)
    for src_name, dst_name in PAIRS:
        out, joints = build_height(os.path.join(SRC, src_name))
        img = Image.fromarray((out * 255.0 + 0.5).astype(np.uint8), mode='L')
        dst = os.path.join(DST, dst_name)
        img.save(dst, quality=92)
        img.resize((512, 512), Image.LANCZOS).save(
            os.path.join(ROOT, 'build', 'tests', dst_name.replace('.jpg', '_preview.png')))
        print('height:', dst, img.size, 'min', round(float(out.min()), 3),
              'max', round(float(out.max()), 3), 'mean', round(float(out.mean()), 3),
              'joints_mean', round(float(joints.mean()), 3))


if __name__ == '__main__':
    main()
