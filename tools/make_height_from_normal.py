"""Build a POM-neutral 4K height map for assets_src/textures/stone_pathway/height.jpg.

The Poly Haven stone_pathway set ships no displacement map, so the engine synthesized a
noisy 512 px fallback. The engine applies GLOBAL POM depth (pomScale 0.048, 16..24 layers)
to every material that has a height map and ignores the pack's pomScaleOverride, so any real
relief (synthesized or integrated from the normal map) turns every flagstone into a raised
pillow / faceted pyramid with dark rims at grazing angles. The height map is therefore
attenuated to a near-flat slab outline (broad joints slightly low, stone faces nearly level,
+-1.5% depth) so the flagstone reads as flat paving with the normal map doing the shading.

Run: python tools/make_height_from_normal.py
"""
import os

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, 'build', 'tests', 'floor_tex', 'stone_pathway')
DST = os.path.join(ROOT, 'assets_src', 'textures', 'stone_pathway', 'height.jpg')


def main():
    nor = np.asarray(Image.open(os.path.join(SRC, 'stone_pathway_nor_gl_4k.jpg')).convert('RGB'),
                     dtype=np.float32) / 255.0
    nx = nor[:, :, 0] * 2.0 - 1.0
    ny = nor[:, :, 1] * 2.0 - 1.0
    nz = np.maximum(nor[:, :, 2] * 2.0 - 1.0, 0.2)
    n = np.sqrt(nx * nx + ny * ny + nz * nz)
    nx, ny, nz = nx / n, ny / n, nz / n
    h, w = nz.shape
    # slopes: p = dh/dcol, q = dh/drow (row grows downward, OpenGL green = +V up)
    p = -nx / nz
    q = ny / nz
    # Frankot-Chellappa integration in the frequency domain
    wc = 2.0 * np.pi * np.fft.fftfreq(w)[None, :]
    wr = 2.0 * np.pi * np.fft.fftfreq(h)[:, None]
    P = np.fft.fft2(p)
    Q = np.fft.fft2(q)
    denom = wc * wc + wr * wr
    denom[0, 0] = 1.0
    Z = (-1j * wc * P - 1j * wr * Q) / denom
    Z[0, 0] = 0.0
    height = np.real(np.fft.ifft2(Z)).astype(np.float32)
    # drop the large-scale drift (keep stone/joint relief, remove the ramp across the tile) and
    # denoise slightly (sigma 0.8 px), both as gaussian filters in the frequency domain
    F = np.fft.fft2(height)
    k2 = wc * wc + wr * wr
    highpass = 1.0 - np.exp(-0.5 * k2 * 160.0 ** 2)
    denoise = np.exp(-0.5 * k2 * 0.8 ** 2)
    height = np.real(np.fft.ifft2(F * highpass * denoise)).astype(np.float32)
    lo, hi = np.percentile(height, 0.5), np.percentile(height, 99.5)
    relief = np.clip((height - lo) / max(hi - lo, 1e-6), 0.0, 1.0)
    # attenuate to a pom-neutral near-flat map (0.5 +- 0.015)
    out = 0.5 + (relief - 0.5) * 0.03
    img = Image.fromarray((out * 255.0 + 0.5).astype(np.uint8), mode='L')
    os.makedirs(os.path.dirname(DST), exist_ok=True)
    img.save(DST, quality=92)
    img.resize((512, 512), Image.LANCZOS).save(os.path.join(ROOT, 'build', 'tests', 'stone_pathway_height_preview.png'))
    print('height:', DST, img.size, 'std', round(float(out.std()), 3))


if __name__ == '__main__':
    main()
