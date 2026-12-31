#!/usr/bin/env python3
"""PNG contact sheets for the texture library and the photogrammetry scans.

Reads
  assets_src/textures/*              PBR texture sets (Poly Haven + character sets)
  assets_src/imported_scans/**       scan textures (albedo/normal/roughness/surface)
  build/scan_previews/*_front.png    4-view Blender previews made by
                                     tools/render_scan_previews.py
Writes PNG sheets into build/texture_sheets/ (or --out) and an INDEX.md.

Usage: python tools/make_texture_sheets.py [--out build/texture_sheets]
"""
from __future__ import annotations

import argparse
import math
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
TEX = ROOT / "assets_src" / "textures"
SCANS = ROOT / "assets_src" / "imported_scans"
IMG_EXT = {".jpg", ".jpeg", ".png", ".webp", ".bmp", ".tga"}
Image.MAX_IMAGE_PIXELS = None
# Downloaded mountain / terrain packs, extracted to D:/assets/_extracted/terrain_2026-12-31.
TERRAIN_EXT = IMG_EXT | {".exr", ".tif", ".tiff"}
TERRAIN_PACK_TITLES = {
    "Jungle_Mountain": "Jungle Mountain",
    "Mountain_Snow": "Mountain Snow",
    "Rocky_Desert": "Rocky Desert",
    "Snow_Mountain": "Snow Mountain",
    "Snow_Covered_Mountain_Range_3b": "Snow Covered Mountain Range (3D Coat)",
    "Snow_Covered_Mountain_Range_FBX": "Snow Covered Mountain Range (FBX)",
    "rocks_shore_a_01_textures": "rocks_shore_a_01",
}

BG = (20, 21, 24)
TILE_BG = (36, 38, 43)
FG = (234, 235, 238)
SUB = (158, 164, 172)
ACCENT = (240, 196, 110)
WARN = (226, 120, 104)

ROLE_ORDER = ["albedo", "normal", "roughness", "ao", "height", "swatch", "other"]
COVER_PREF = {
    "dwarf": "dwarf_body_basecolor.jpg",
    "house": "tile_stonefloor_height.png",
    "castle_wall": "castle_wall_no_rocks_height.jpg",
    "eyes": "brown_eye.png",
    "knight_sleeve": "albedo.png",
}
# Sets whose layout is not the standard albedo/normal/roughness row sheet.
SPECIAL_SETS = {"dwarf", "house", "castle_wall", "eyes", "knight_sleeve"}


def load_font(size: int, bold: bool = False) -> ImageFont.FreeTypeFont:
    names = ["segoeuib.ttf" if bold else "segoeui.ttf",
             "arialbd.ttf" if bold else "arial.ttf",
             "DejaVuSans-Bold.ttf" if bold else "DejaVuSans.ttf"]
    roots = [Path("C:/Windows/Fonts"), Path("/usr/share/fonts/truetype/dejavu")]
    for n in names:
        for r in roots:
            p = r / n
            if p.exists():
                try:
                    return ImageFont.truetype(str(p), size)
                except Exception:
                    pass
    try:
        return ImageFont.load_default(size=size)
    except TypeError:
        return ImageFont.load_default()


def images_in(folder: Path) -> list[Path]:
    if not folder.is_dir():
        return []
    return sorted((p for p in folder.iterdir() if p.is_file() and p.suffix.lower() in IMG_EXT),
                  key=lambda p: p.name.lower())


def float_to_l(im: Image.Image) -> Image.Image:
    """16/32-bit single channel height, mask or erosion map -> stretched 8-bit grey."""
    import numpy as np
    arr = np.asarray(im, dtype=np.float32)
    lo, hi = (float(v) for v in np.percentile(arr[::8, ::8], [1, 99]))
    arr = np.clip((arr - lo) / max(hi - lo, 1e-6), 0.0, 1.0)
    return Image.fromarray((arr * 255.0 + 0.5).astype(np.uint8), "L")


def load_thumb(path: Path, size: int) -> Image.Image | None:
    try:
        im = Image.open(path)
        if im.format == "JPEG":
            im.draft("RGB", (size * 2, size * 2))
        im.load()
    except Exception:
        return None
    if im.mode in ("F", "I", "I;16", "I;16B", "I;16L", "I;16N"):
        im = float_to_l(im)
    if im.mode in ("RGBA", "LA", "P"):
        im = im.convert("RGBA")
        flat = Image.new("RGBA", im.size, TILE_BG + (255,))
        flat.alpha_composite(im)
        im = flat.convert("RGB")
    else:
        im = im.convert("RGB")
    im.thumbnail((size, size), Image.Resampling.LANCZOS)
    return im


def fit_text(draw: ImageDraw.ImageDraw, text: str, font, maxw: float) -> str:
    if draw.textlength(text, font=font) <= maxw:
        return text
    lo, hi = 0, len(text)
    while lo < hi:
        mid = (lo + hi + 1) // 2
        if draw.textlength(text[:mid] + "...", font=font) <= maxw:
            lo = mid
        else:
            hi = mid - 1
    return text[:lo] + "..."


def image_dims(path: Path) -> str:
    try:
        with Image.open(path) as im:
            return f"{im.width}x{im.height}"
    except Exception:
        return "?"


def paste_thumb(sheet: Image.Image, path: Path, x: int, y: int, tile: int) -> None:
    draw = ImageDraw.Draw(sheet)
    draw.rectangle([x, y, x + tile - 1, y + tile - 1], fill=TILE_BG)
    im = load_thumb(path, tile - 4)
    if im is None:
        f = load_font(14, bold=True)
        draw.text((x + tile // 2, y + tile // 2), "?", fill=WARN, font=f, anchor="mm")
        return
    sheet.paste(im, (x + (tile - im.width) // 2, y + (tile - im.height) // 2))


def grid_sheet(cells: list[tuple[Path, str, str]], out_path: Path, cols: int, tile: int,
               label_size: int = 15, sub_size: int = 11, title: str | None = None,
               label_h: int | None = None) -> None:
    """One page: cells of (image path, label, sublabel) in a cols x rows grid."""
    if not cells:
        return
    pad = 14
    if label_h is None:
        label_h = label_size + (sub_size + 3 if any(c[2] for c in cells) else 0) + 8
    head = 46 if title else 0
    rows = math.ceil(len(cells) / cols)
    width = pad + cols * (tile + pad)
    height = head + pad + rows * (tile + label_h + pad)
    sheet = Image.new("RGB", (width, height), BG)
    draw = ImageDraw.Draw(sheet)
    f_label = load_font(label_size, bold=True)
    f_sub = load_font(sub_size)
    f_title = load_font(22, bold=True)
    if title:
        draw.text((pad, 13), title, fill=ACCENT, font=f_title)
    for i, (path, label, sub) in enumerate(cells):
        cx = pad + (i % cols) * (tile + pad)
        cy = head + pad + (i // cols) * (tile + label_h + pad)
        paste_thumb(sheet, path, cx, cy, tile)
        ty = cy + tile + 4
        draw.text((cx, ty), fit_text(draw, label, f_label, tile), fill=FG, font=f_label)
        if sub:
            draw.text((cx, ty + label_size + 4), fit_text(draw, sub, f_sub, tile), fill=SUB, font=f_sub)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(out_path)


def paginate(items: list, per_page: int) -> list[list]:
    return [items[i:i + per_page] for i in range(0, len(items), per_page)]


def map_role(path: Path) -> str:
    n = path.stem.lower()
    if "swatch" in n:
        return "swatch"
    if "albedo" in n or "basecolor" in n or "base_color" in n or "diff" in n or n == "color":
        return "albedo"
    if "normal" in n or n.endswith("_n") or n.startswith("normal"):
        return "normal"
    if "rough" in n:
        return "roughness"
    if n == "ao" or "occlusion" in n:
        return "ao"
    if "height" in n or "disp" in n:
        return "height"
    return "other"


def cover_for(folder: Path) -> Path | None:
    files = images_in(folder)
    if not files:
        return None
    pref = COVER_PREF.get(folder.name)
    if pref:
        p = folder / pref
        if p.exists():
            return p
    by_name = {p.name.lower(): p for p in files}
    for cand in ("albedo.jpg", "albedo.png", "swatch.jpg"):
        if cand in by_name:
            return by_name[cand]
    for role in ("albedo", "normal", "roughness", "height", "other"):
        hits = [p for p in files if map_role(p) == role]
        if hits:
            return hits[0]
    return files[0]


# ---------------------------------------------------------------- texture sets
def build_texture_sheets(out: Path, index: list[str]) -> None:
    sets = sorted((d for d in TEX.iterdir() if d.is_dir()), key=lambda d: d.name.lower())
    overview: list[tuple[Path, str, str]] = []
    rows: list[tuple[str, dict[str, Path], list[str]]] = []
    dwarf_files: list[Path] = []
    house_files: list[Path] = []
    special_cells: list[tuple[Path, str, str]] = []
    missing: list[str] = []

    for folder in sets:
        files = images_in(folder)
        if not files:
            missing.append(folder.name)
            continue
        cover = cover_for(folder)
        dims = image_dims(cover) if cover else ""
        overview.append((cover, folder.name, f"{len(files)} files, {dims}"))
        by_role: dict[str, Path] = {}
        for p in files:
            by_role.setdefault(map_role(p), p)
        if folder.name == "dwarf":
            dwarf_files = files
        elif folder.name == "house":
            house_files = files
        elif folder.name in SPECIAL_SETS:
            for p in files:
                special_cells.append((p, p.name, folder.name))
        elif "albedo" in by_role:
            rows.append((folder.name, by_role, [p.name for p in files]))
        else:
            for p in files:
                special_cells.append((p, p.name, folder.name))

    # 1. Overview pages: every set's cover tile.
    pages = paginate(overview, 24)
    for i, page in enumerate(pages, 1):
        name = f"textures_overview_{i}.png"
        grid_sheet(page, out / name, cols=6, tile=288,
                   title=f"Texture assets ({len(overview)} sets) - overview {i}/{len(pages)}")
        index.append(f"{name}: overview page {i}/{len(pages)} ({len(page)} sets)")

    # 2. Map rows: one row per standard PBR set, columns are the map channels.
    if rows:
        cols_used = [r for r in ROLE_ORDER if any(r in by_role for _, by_role, _ in rows)]
        pad, tile, label_col, head = 14, 146, 196, 62
        per = 12
        rpages = paginate(rows, per)
        for pi, page in enumerate(rpages, 1):
            height = head + pad + len(page) * (tile + 12 + pad)
            width = pad + label_col + len(cols_used) * (tile + 10) + pad
            sheet = Image.new("RGB", (width, height), BG)
            draw = ImageDraw.Draw(sheet)
            f_title = load_font(20, bold=True)
            f_head = load_font(13, bold=True)
            f_name = load_font(13, bold=True)
            f_sub = load_font(10)
            draw.text((pad, 8), f"Texture maps - {len(rows)} PBR sets - page {pi}/{len(rpages)}",
                      fill=ACCENT, font=f_title)
            for ci, role in enumerate(cols_used):
                x = pad + label_col + ci * (tile + 10)
                draw.text((x, 38), role.upper(), fill=SUB, font=f_head)
            for ri, (set_name, by_role, names) in enumerate(page):
                y = head + pad + ri * (tile + 12 + pad)
                draw.text((pad, y + 6), fit_text(draw, set_name, f_name, label_col - 10), fill=FG, font=f_name)
                draw.text((pad, y + 26), f"{len(names)} files", fill=SUB, font=f_sub)
                for ci, role in enumerate(cols_used):
                    x = pad + label_col + ci * (tile + 10)
                    p = by_role.get(role)
                    if p is not None:
                        paste_thumb(sheet, p, x, y, tile)
            name = f"textures_maps_{pi}.png"
            sheet.save(out / name)
            index.append(f"{name}: map rows page {pi}/{len(rpages)} ({len(page)} sets, columns: {', '.join(cols_used)})")

    # 3. Dwarf character set: every file in the folder.
    if dwarf_files:
        cells = [(p, p.stem, "") for p in dwarf_files]
        dpages = paginate(cells, 72)
        for i, page in enumerate(dpages, 1):
            name = f"textures_dwarf_{i}.png"
            grid_sheet(page, out / name, cols=8, tile=160, label_size=11, sub_size=9, label_h=20,
                       title=f"dwarf character textures ({len(cells)} files) - page {i}/{len(dpages)}")
            index.append(f"{name}: dwarf character set page {i}/{len(dpages)} ({len(page)} files)")

    # 4. House height maps.
    if house_files:
        cells = [(p, p.stem, "") for p in house_files]
        name = "textures_house_heights_1.png"
        grid_sheet(cells, out / name, cols=5, tile=220, label_size=13, sub_size=9, label_h=22,
                   title=f"House height maps ({len(cells)} files)")
        index.append(f"{name}: house height maps ({len(cells)} files)")

    # 5. Special sets: eyes, knight sleeve, castle wall height probes.
    if special_cells:
        name = "textures_specials_1.png"
        grid_sheet(special_cells, out / name, cols=4, tile=300, label_size=14, sub_size=11,
                   title=f"Character / probe textures ({len(special_cells)} files)")
        index.append(f"{name}: special sets ({len(special_cells)} files)")

    if missing:
        index.append("empty texture folders: " + ", ".join(missing))


# ---------------------------------------------------------------------- scans
def build_scan_texture_sheets(out: Path, index: list[str]) -> None:
    files = sorted((p for p in SCANS.rglob("*") if p.is_file() and p.suffix.lower() in IMG_EXT),
                   key=lambda p: str(p).lower())
    cells = []
    for p in files:
        rel = p.relative_to(SCANS)
        sub = str(rel.parent).replace("\\", "/")
        cells.append((p, p.name, f"{sub} | {image_dims(p)}"))
    if not cells:
        return
    pages = paginate(cells, 15)
    for i, page in enumerate(pages, 1):
        name = f"scans_textures_{i}.png"
        grid_sheet(page, out / name, cols=5, tile=300, label_size=12, sub_size=10,
                   title=f"Photogrammetry scan textures ({len(cells)} images) - page {i}/{len(pages)}")
        index.append(f"{name}: scan textures page {i}/{len(pages)} ({len(page)} images)")


def build_scan_preview_sheets(out: Path, previews: Path, index: list[str]) -> None:
    stems: list[Path] = []
    if previews.is_dir():
        for front in sorted(previews.glob("*_front.png")):
            stem = front.name[:-len("_front.png")]
            if not any(stem.endswith(s) for s in ("_preview",)):
                stems.append(previews / stem)
    if not stems:
        return
    preview_files: list[Path] = []
    for base in stems:
        name = base.name
        views = [base.parent / f"{name}_{v}.png" for v in ("front", "quarter", "side", "back")]
        present = [v for v in views if v.exists()]
        if not present:
            continue
        tile = 300
        sheet = Image.new("RGB", (tile * 2, tile * 2), BG)
        for i, v in enumerate(present[:4]):
            im = load_thumb(v, tile)
            if im is not None:
                sheet.paste(im, ((i % 2) * tile + (tile - im.width) // 2,
                                 (i // 2) * tile + (tile - im.height) // 2))
        out_file = base.parent / f"{name}_preview.png"
        sheet.save(out_file)
        preview_files.append(out_file)
    cells = [(p, p.name[:-len("_preview.png")], "") for p in preview_files]
    pages = paginate(cells, 16)
    for i, page in enumerate(pages, 1):
        name = f"scans_previews_{i}.png"
        grid_sheet(page, out / name, cols=4, tile=300, label_size=14, sub_size=10, label_h=24,
                   title=f"Photogrammetry scans - Blender 4-view preview ({len(cells)} models) - page {i}/{len(pages)}")
        index.append(f"{name}: scan previews page {i}/{len(pages)} ({len(page)} models)")


def build_newest_sheets(out: Path, index: list[str]) -> None:
    """Newest generated assets: the Trellis armor/chest 4-view sheets and maps."""
    src = ROOT / "build" / "trellis2_preview"
    if not src.is_dir():
        return
    cells: list[tuple[Path, str, str]] = []
    for p in sorted(src.glob("*_views.png")):
        stem = p.name[:-len("_views.png")]
        cells.append((p, stem, "4-view preview"))
    for name in ("chest_basecolor_1k.png", "chest_mr_1k.png",
                 "trellis2_chest_basecolor.png", "trellis2_chest_metallic_roughness.png"):
        p = src / name
        if p.exists():
            cells.append((p, name, f"texture {image_dims(p)}"))
    if not cells:
        return
    pages = paginate(cells, 16)
    for i, page in enumerate(pages, 1):
        name = f"newest_assets_{i}.png"
        grid_sheet(page, out / name, cols=4, tile=320, label_size=13, sub_size=10,
                   title=f"Newest assets (Trellis armor, chest and maps) - page {i}/{len(pages)}")
        index.append(f"{name}: newest assets page {i}/{len(pages)} ({len(page)} items)")


def build_terrain_material_rows(out: Path, index: list[str], pack_dir: Path, title: str) -> None:
    """FBX scan set: one row per material with its TGA map channels."""
    groups: dict[str, dict[str, Path]] = {}
    for p in sorted(pack_dir.iterdir()):
        if p.suffix.lower() != ".tga" or "_ID" not in p.stem:
            continue
        base, role = p.stem.rsplit("_", 1)
        groups.setdefault(base, {})[role] = p
    rows = [("ID" + base.rsplit("_ID", 1)[1], maps) for base, maps in sorted(groups.items())]
    if not rows:
        return
    cols_used = [r for r in ("ao", "bump", "diffuse", "gloss", "normal", "specular")
                 if any(r in maps for _, maps in rows)]
    pad, tile, label_col, head, per = 14, 146, 150, 62, 12
    pages = paginate(rows, per)
    for pi, page in enumerate(pages, 1):
        height = head + pad + len(page) * (tile + 12 + pad)
        width = pad + label_col + len(cols_used) * (tile + 10) + pad
        sheet = Image.new("RGB", (width, height), BG)
        draw = ImageDraw.Draw(sheet)
        f_title = load_font(20, bold=True)
        f_head = load_font(13, bold=True)
        f_name = load_font(13, bold=True)
        draw.text((pad, 8), f"{title} - {len(rows)} materials - page {pi}/{len(pages)}",
                  fill=ACCENT, font=f_title)
        for ci, role in enumerate(cols_used):
            draw.text((pad + label_col + ci * (tile + 10), 38), role.upper(), fill=SUB, font=f_head)
        for ri, (mat_id, maps) in enumerate(page):
            y = head + pad + ri * (tile + 12 + pad)
            draw.text((pad, y + 6), mat_id, fill=FG, font=f_name)
            for ci, role in enumerate(cols_used):
                p = maps.get(role)
                if p is not None:
                    paste_thumb(sheet, p, pad + label_col + ci * (tile + 10), y, tile)
        name = f"terrain_snow_covered_mountain_range_fbx_{pi}.png"
        sheet.save(out / name)
        index.append(f"{name}: {title} material map rows - page {pi}/{len(pages)} ({len(page)} materials)")


def build_terrain_sheets(out: Path, index: list[str], src: Path, previews: Path) -> None:
    """Downloaded mountain / terrain packs: their maps, height maps and renders."""
    if not src.is_dir():
        return
    for pack_dir in sorted((d for d in src.iterdir() if d.is_dir()), key=lambda d: d.name.lower()):
        title = TERRAIN_PACK_TITLES.get(pack_dir.name, pack_dir.name.replace("_", " "))
        files = sorted((p for p in pack_dir.rglob("*") if p.is_file() and p.suffix.lower() in TERRAIN_EXT),
                       key=lambda p: str(p).lower())
        if not files:
            continue
        if pack_dir.name == "Snow_Covered_Mountain_Range_FBX":
            build_terrain_material_rows(out, index, pack_dir, title)
            continue
        cells: list[tuple[Path, str, str]] = []
        for p in files:
            rel = str(p.relative_to(pack_dir).parent).replace("\\", "/")
            if p.suffix.lower() == ".exr":
                prev = previews / pack_dir.name / (p.stem + ".png")
                if prev.exists():
                    cells.append((prev, p.name, f"exr preview | {image_dims(prev)}"))
                continue
            sub = f"{rel} | {image_dims(p)}" if rel != "." else image_dims(p)
            cells.append((p, p.name, sub))
        if not cells:
            continue
        slug = pack_dir.name.lower()
        pages = paginate(cells, 12)
        for i, page in enumerate(pages, 1):
            name = f"terrain_{slug}_{i}.png"
            grid_sheet(page, out / name, cols=4, tile=300, label_size=13, sub_size=10, label_h=32,
                       title=f"{title} - maps and previews ({len(cells)} images) - page {i}/{len(pages)}")
            index.append(f"{name}: {title} page {i}/{len(pages)} ({len(page)} images)")


def build_terrain_model_sheets(out: Path, index: list[str]) -> None:
    """4-view renders of the downloaded terrain meshes (tools/preview_terrain_models.py)."""
    src = ROOT / "build" / "terrain_model_previews"
    if not src.is_dir():
        return
    cells: list[tuple[Path, str, str]] = []
    for front in sorted(src.glob("*_front.png")):
        stem = front.name[:-len("_front.png")]
        views = [src / f"{stem}_{v}.png" for v in ("front", "quarter", "side", "back")]
        present = [v for v in views if v.exists()]
        if not present:
            continue
        tile = 320
        sheet4 = Image.new("RGB", (tile * 2, tile * 2), BG)
        for i, v in enumerate(present[:4]):
            im = load_thumb(v, tile)
            if im is not None:
                sheet4.paste(im, ((i % 2) * tile + (tile - im.width) // 2,
                                  (i // 2) * tile + (tile - im.height) // 2))
        out_file = src / f"{stem}_views.png"
        sheet4.save(out_file)
        meta = src / f"{stem}.txt"
        sub = meta.read_text(encoding="utf-8").strip().splitlines()[0][:110] if meta.exists() else ""
        cells.append((out_file, stem, sub))
    if not cells:
        return
    pages = paginate(cells, 16)
    for i, page in enumerate(pages, 1):
        name = f"terrain_models_{i}.png"
        grid_sheet(page, out / name, cols=4, tile=320, label_size=13, sub_size=10,
                   title=f"Terrain meshes - 4-view preview ({len(cells)} models) - page {i}/{len(pages)}")
        index.append(f"{name}: terrain mesh previews page {i}/{len(pages)} ({len(page)} models)")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=str(ROOT / "build" / "texture_sheets"))
    ap.add_argument("--previews", default=str(ROOT / "build" / "scan_previews"))
    ap.add_argument("--terrain-src", default="D:/assets/_extracted/terrain_2026-12-31")
    ap.add_argument("--terrain-previews", default=str(ROOT / "build" / "terrain_exr_previews"))
    args = ap.parse_args()
    out = Path(args.out)
    previews = Path(args.previews)
    out.mkdir(parents=True, exist_ok=True)
    index: list[str] = []
    build_texture_sheets(out, index)
    build_scan_texture_sheets(out, index)
    build_scan_preview_sheets(out, previews, index)
    build_newest_sheets(out, index)
    build_terrain_sheets(out, index, Path(args.terrain_src), Path(args.terrain_previews))
    build_terrain_model_sheets(out, index)
    (out / "INDEX.md").write_text(
        "# Texture and photogrammetry scan contact sheets\n\n"
        "Generated by tools/make_texture_sheets.py\n\n"
        + "\n".join(f"- {line}" for line in index) + "\n", encoding="utf-8")
    for line in index:
        print("[sheets]", line)
    print(f"[sheets] written to {out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
