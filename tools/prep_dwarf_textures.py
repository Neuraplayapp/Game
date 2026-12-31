"""Prepare the dwarf's real PBR textures for the glTF character pipeline.

Source: D:/ASSETS/dwarf/ue_export/Dwarf (full-resolution textures exported from
the UE 4.21 Dwarf project with UE Viewer: Textures/ and Materials/EyeMaterials).
Writes optimised, consistently named maps to assets_src/textures/dwarf/:

  dwarf_<slot>_basecolor.png   sRGB albedo
  dwarf_<slot>_normal.png      tangent normal, green flipped DX -> GL (engine
                               tangent basis expects +V / OpenGL)
  dwarf_<slot>_orm.png         packed occlusion(R) roughness(G) metallic(B)

Run: python tools/prep_dwarf_textures.py
"""
import os

import numpy as np
from PIL import Image
from scipy.ndimage import binary_dilation, distance_transform_edt, gaussian_filter

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = 'D:/ASSETS/dwarf/ue_export/Dwarf'
OUT = os.path.join(ROOT, 'assets_src', 'textures', 'dwarf')

T = SRC + '/Textures'
E = SRC + '/Materials/EyeMaterials/Textures'

# output name -> (source file, target max size, kind)
MAPS = {
    'dwarf_body_basecolor': (T + '/Skin/T_Dwarf_Body_BaseColor.png', 2048, 'srgb'),
    'dwarf_body_normal': (T + '/Skin/T_Dwarf_Body_Normal.png', 2048, 'normal'),
    'dwarf_body_orm': (T + '/Skin/T_Dwarf_Body_ORM.png', 1024, 'data'),
    'dwarf_face_basecolor': (T + '/Skin/T_Dwarf_Face_BaseColor.png', 2048, 'srgb'),
    'dwarf_face_paint_basecolor': (T + '/Skin/T_Dwarf_Face_Paint_BaseColor.png', 2048, 'srgb'),
    'dwarf_face_normal': (T + '/Skin/T_Dwarf_Face_Normal.png', 2048, 'normal'),
    'dwarf_face_specular': (T + '/Skin/T_Dwarf_Face_Specular.png', 1024, 'data'),
    'dwarf_face_mask': (T + '/Skin/T_Dwarf_Face_Mask.png', 1024, 'data'),
    'dwarf_face_paint_mask': (T + '/T_Dwarf_FacePaint_Mask1.png', 1024, 'data'),
    'dwarf_hair_albedo': (T + '/Hair/T_Dwarf_Hair_albedo.png', 2048, 'rgba'),
    'dwarf_hair_mask': (T + '/Hair/T_Dwarf_Hair_Mask.png', 1024, 'data'),
    'dwarf_eye_sclera': (E + '/eye_sclera_right_clr.png', 1024, 'srgb'),
    'dwarf_eye_iris': (T + '/Skin/T_Dwarf_EyeIrisBaseColor.png', 512, 'srgb'),
    'dwarf_teeth_basecolor': (T + '/Skin/T_Dwarf_teeth_Color.png', 512, 'srgb'),
    'dwarf_teeth_normal': (T + '/Skin/T_Dwarf_teeth_Normal.png', 512, 'normal'),
    'dwarf_clo1_basecolor': (T + '/T_Dwarf_clo1_BaseColor.png', 1024, 'srgb'),
    'dwarf_clo1_normal': (T + '/T_Dwarf_clo1_Normal.png', 1024, 'normal'),
    'dwarf_clo1_orm': (T + '/T_Dwarf_clo1_OcclusionRoughnessMetallic.png', 1024, 'data'),
    'dwarf_clo2_basecolor': (T + '/T_Dwarf_clo2_BaseColor.png', 1024, 'srgb'),
    'dwarf_clo2_normal': (T + '/T_Dwarf_clo2_Normal.png', 1024, 'normal'),
    'dwarf_clo2_orm': (T + '/T_Dwarf_clo2_OcclusionRoughnessMetallic.png', 1024, 'data'),
    'dwarf_bracelet_basecolor': (T + '/T_Dwarf_Bracelet_BaseColor.png', 1024, 'srgb'),
    'dwarf_bracelet_normal': (T + '/T_Dwarf_Bracelet_Normal.png', 1024, 'normal'),
    'dwarf_bracelet_orm': (T + '/T_Dwarf_Bracelet_OcclusionRoughnessMetallic.png', 1024, 'data'),
    'dwarf_axe_basecolor': (T + '/T_Dwarf_Axe_BaseColor.png', 1024, 'srgb'),
    'dwarf_axe_normal': (T + '/T_Dwarf_Axe_Normal.png', 1024, 'normal'),
    'dwarf_axe_orm': (T + '/T_Dwarf_Axe_OcclusionRoughnessMetallic.png', 1024, 'data'),
}


# Alpha-cutout hair cards: RGB tinted strand colour, alpha from the UE opacity maps.
MASK_ALBEDOS = {
    'dwarf_brows_albedo': (T + '/Hair/T_Dwarf_Brows_Opacity.png', (0.19, 0.13, 0.085), 1024),
    'dwarf_lash_albedo': (T + '/Hair/T_Dwarf_Eyelash_Opacity.png', (0.05, 0.04, 0.035), 1024),
}


def compose_mask_albedo(op_src, color, size):
    im = Image.open(op_src).convert('L').resize((size, size), Image.LANCZOS)
    a = np.asarray(im).astype(np.float32) / 255.0
    a = np.clip((a - 0.12) * 1.7, 0.0, 1.0)
    rgba = np.empty((size, size, 4), dtype=np.float32)
    shade = 0.55 + 0.45 * a
    for c in range(3):
        rgba[..., c] = color[c] * shade * 255.0
    rgba[..., 3] = a * 255.0
    return Image.fromarray(np.clip(rgba, 0, 255).astype(np.uint8), 'RGBA')


# Roughness remap (lo + hi * G) for ORM G channels: the raw UE maps carry very
# low skin/leather roughness (0..0.5) which reads oily under the engine's
# direct roughness = G * factor shading. Raise to matte character ranges.
REMAP_ROUGH = {
    'dwarf_body_orm': (0.45, 0.55),
    'dwarf_clo1_orm': (0.30, 0.70),
    'dwarf_clo2_orm': (0.30, 0.70),
    'dwarf_bracelet_orm': (0.20, 0.80),
    'dwarf_axe_orm': (0.20, 0.80),
}


def load_rgb(path):
    im = Image.open(path)
    if im.mode == 'RGBA':
        # Flatten over black; these maps are opaque except stray alpha channels.
        bg = Image.new('RGB', im.size, (0, 0, 0))
        bg.paste(im.convert('RGB'), mask=im.split()[3])
        return bg
    return im.convert('RGB')


def make_body_tattoo_maps():
    """Split the baked body tattoos (UE T_Dwarf_BodyPaint_Mask1) out of the body
    basecolor: save a clean healed-skin basecolor (embedded in dwarf.glb) plus
    the original tattooed basecolor used by the character-creation 'Body tattoos'
    menu option (the engine swaps lambert5's baseColorTexture between the two).

    The source body basecolor has uniform dark ink (sRGB ~0.122,0.149,0.138)
    wherever the paint mask is set (arms knotwork, arm bands, wrist band, back
    knot)."""
    size = 2048
    src_path = T + '/Skin/T_Dwarf_Body_BaseColor.png'
    mask_path = T + '/T_Dwarf_BodyPaint_Mask1.png'
    if not os.path.isfile(src_path) or not os.path.isfile(mask_path):
        print('BODY TATTOO MAPS: source missing, kept tattooed basecolor')
        return
    img = np.asarray(Image.open(src_path).convert('RGB').resize((size, size), Image.LANCZOS),
                     dtype=np.float32) / 255.0
    out_tat = os.path.join(OUT, 'dwarf_body_basecolor_tattooed.jpg')
    Image.open(src_path).convert('RGB').resize((size, size), Image.LANCZOS).save(
        out_tat, quality=92)
    print('%-28s %-24s tattooed -> %s' % (
        'dwarf_body_basecolor_tattooed', 'T_Dwarf_Body_BaseColor', os.path.getsize(out_tat)))
    mk_im = Image.open(mask_path).convert('RGB').resize((size, size), Image.BILINEAR)
    mask = np.asarray(mk_im, dtype=np.float32)[..., 0] / 255.0
    # Heal: fill the ink strokes from the surrounding skin with a normalised
    # gaussian extrapolation (plus a few diffusion passes to remove seams).
    hole = binary_dilation(mask > 0.02, iterations=2)
    # Only real skin texels seed the fill: the atlas padding around the UV
    # islands is black, and near the arm bands it sits right next to the ink.
    valid = ((~hole) & (img.mean(axis=-1) > 0.30))
    _, (iy, ix) = distance_transform_edt(~valid, return_indices=True)
    nearest = img[iy, ix]
    validf = valid.astype(np.float32)
    sigma = 16.0
    den = gaussian_filter(validf, sigma)
    fill = gaussian_filter(img * validf[..., None], (sigma, sigma, 0)) / np.maximum(
        den[..., None], 1e-3)
    lowconf = den < 0.02
    fill = np.where(lowconf[..., None], nearest, fill)
    clean = np.where(hole[..., None], fill, img)
    seed = (hole | valid).astype(np.float32)
    for _ in range(40):
        acc = np.zeros_like(clean)
        wacc = np.zeros_like(seed)
        for axis, step in ((0, 1), (0, -1), (1, 1), (1, -1)):
            acc += np.roll(clean * seed[..., None], step, axis=axis)
            wacc += np.roll(seed, step, axis=axis)
        avg = acc / np.maximum(wacc[..., None], 1e-4)
        clean = np.where(hole[..., None], avg, clean)
    clean = np.where(hole[..., None], gaussian_filter(clean, (2.0, 2.0, 0)), clean)
    out_clean = os.path.join(OUT, 'dwarf_body_basecolor.jpg')
    Image.fromarray(np.clip(clean * 255.0 + 0.5, 0, 255).astype(np.uint8), 'RGB').save(
        out_clean, quality=92)
    print('%-28s %-24s clean heal frac=%.3f -> %s' % (
        'dwarf_body_basecolor', 'BodyPaint_Mask1', float(hole.mean()), os.path.getsize(out_clean)))


def main():
    os.makedirs(OUT, exist_ok=True)
    missing = []
    for name, (src, max_size, kind) in MAPS.items():
        if not os.path.isfile(src):
            missing.append((name, src))
            continue
        im = Image.open(src)
        if kind == 'rgba':
            im = im.convert('RGBA')
        else:
            im = load_rgb(src)
        w, h = im.size
        scale = min(1.0, float(max_size) / float(max(w, h)))
        if scale < 1.0:
            im = im.resize((max(1, int(round(w * scale))), max(1, int(round(h * scale)))), Image.LANCZOS)
        arr = np.asarray(im).astype(np.uint8)
        if kind == 'normal':
            arr[:, :, 1] = 255 - arr[:, :, 1]
            im = Image.fromarray(arr, 'RGB')
        if kind == 'data' and name in REMAP_ROUGH:
            lo, hi = REMAP_ROUGH[name]
            g = lo + hi * (arr[:, :, 1].astype(np.float32) / 255.0)
            arr[:, :, 1] = np.clip(g * 255.0, 0, 255).astype(np.uint8)
            im = Image.fromarray(arr, 'RGB')
        if kind == 'srgb':
            out = os.path.join(OUT, name + '.jpg')
            im.save(out, quality=92)
        else:
            out = os.path.join(OUT, name + '.png')
            im.save(out, optimize=True)
        print('%-28s %-24s %s %dx%d -> %s' % (name, os.path.basename(src), kind, im.size[0], im.size[1], os.path.getsize(out)))
    for name, (src, color, size) in MASK_ALBEDOS.items():
        if not os.path.isfile(src):
            missing.append((name, src))
            continue
        im = compose_mask_albedo(src, color, size)
        out = os.path.join(OUT, name + '.png')
        im.save(out, optimize=True)
        print('%-28s %-24s rgba %dx%d -> %s' % (name, os.path.basename(src), im.size[0], im.size[1], os.path.getsize(out)))
    if missing:
        for n, s in missing:
            print('MISSING', n, s)
        return 1
    make_body_tattoo_maps()
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
