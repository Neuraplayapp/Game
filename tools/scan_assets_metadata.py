#!/usr/bin/env python3
"""Scan assets_src/ and D:/ASSETS into one metadata table.

Outputs:
  ASSETS_METADATA.md   human-readable table
  assets_metadata.json machine-readable rows

Fields: asset, category, path, polygons, solid, texture_max, scale, skeleton,
licence, source/notes. Unknown fields are explicit (cook v1 will validate solids).
"""
import json
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "assets_src")
D_ASSETS = r"D:\ASSETS"


def read_gltf_json(path):
    try:
        if path.lower().endswith(".glb"):
            with open(path, "rb") as f:
                head = f.read(20)
                if len(head) < 20 or head[:4] != b"glTF":
                    return None, b""
                jlen = struct.unpack("<I", head[12:16])[0]
                jtype = head[16:20]
                if jtype != b"JSON":
                    return None, b""
                j = json.loads(f.read(jlen).decode("utf-8", errors="replace"))
                # locate BIN chunk
                bin_data = b""
                while True:
                    ch = f.read(8)
                    if len(ch) < 8:
                        break
                    clen, ctype = struct.unpack("<II", ch)
                    if ctype == 0x004E4942:  # BIN\0
                        bin_data = f.read(clen)
                        break
                    f.seek(clen, os.SEEK_CUR)
                return j, bin_data
        if path.lower().endswith(".gltf"):
            with open(path, "r", encoding="utf-8", errors="replace") as f:
                return json.load(f), b""
    except Exception:
        return None, b""
    return None, b""


def image_dims(data):
    if len(data) < 32:
        return 0
    if data[:8] == b"\x89PNG\r\n\x1a\n":
        w, h = struct.unpack(">II", data[16:24])
        return max(w, h)
    if data[:2] == b"\xff\xd8":
        i = 2
        while i + 9 < len(data):
            if data[i] != 0xFF:
                i += 1
                continue
            marker = data[i + 1]
            if marker in (0xC0, 0xC1, 0xC2, 0xC3, 0xC5, 0xC6, 0xC7,
                          0xC9, 0xCA, 0xCB, 0xCD, 0xCE, 0xCF):
                h, w = struct.unpack(">HH", data[i + 5:i + 9])
                return max(w, h)
            if marker in (0xD8, 0xD9):
                i += 2
                continue
            seglen = struct.unpack(">H", data[i + 2:i + 4])[0]
            i += 2 + seglen
    return 0


def gltf_stats(path):
    j, bin_data = read_gltf_json(path)
    if not isinstance(j, dict):
        return None
    polys = 0
    accessors = j.get("accessors", [])
    for mesh in j.get("meshes", []):
        for prim in mesh.get("primitives", []):
            if "indices" in prim:
                idx = prim["indices"]
                if 0 <= idx < len(accessors):
                    polys += int(accessors[idx].get("count", 0)) // 3
            else:
                pos = prim.get("attributes", {}).get("POSITION", -1)
                if 0 <= pos < len(accessors):
                    polys += int(accessors[pos].get("count", 0)) // 3
    skins = j.get("skins", [])
    joints = max((len(s.get("joints", [])) for s in skins), default=0)
    max_tex = 0
    base = os.path.dirname(path)
    for img in j.get("images", []):
        dim = 0
        uri = img.get("uri", "")
        if uri and not uri.startswith("data:"):
            p = os.path.join(base, uri.replace("/", os.sep))
            if os.path.exists(p):
                try:
                    with open(p, "rb") as f:
                        dim = image_dims(f.read(65536))
                except Exception:
                    dim = 0
        elif "bufferView" in img and bin_data:
            bv = j.get("bufferViews", [])[img["bufferView"]]
            off = int(bv.get("byteOffset", 0))
            length = int(bv.get("byteLength", 0))
            dim = image_dims(bin_data[off:off + min(length, 65536)])
        max_tex = max(max_tex, dim)
    return {"polygons": polys, "joints": joints, "texture_max": max_tex,
            "meshes": len(j.get("meshes", []))}


def scan_dir(root, base_label):
    rows = []
    for r, ds, fs in os.walk(root):
        ds.sort()
        fs.sort()
        for f in fs:
            p = os.path.join(r, f)
            rel = os.path.relpath(p, root).replace(os.sep, "/")
            ext = os.path.splitext(f)[1].lower()
            try:
                size = os.path.getsize(p)
            except OSError:
                size = 0
            row = {
                "asset": f, "category": base_label, "path": rel, "bytes": size,
                "polygons": None, "solid": "unknown (cook pending)",
                "texture_max": "", "scale": "", "skeleton": "",
                "licence": "unknown", "source": base_label,
            }
            if ext in (".glb", ".gltf"):
                stats = gltf_stats(p)
                if stats is not None:
                    row["polygons"] = stats["polygons"]
                    row["texture_max"] = stats["texture_max"] or ""
                    row["skeleton"] = f"{stats['joints']} joints" if stats["joints"] > 0 else ""
            elif ext in (".jpg", ".jpeg", ".png"):
                try:
                    with open(p, "rb") as f:
                        row["texture_max"] = image_dims(f.read(65536)) or ""
                except Exception:
                    pass
            rows.append(row)
    return rows


def main():
    manifest = {}
    mpath = os.path.join(SRC, "ASSETS_MANIFEST.json")
    if os.path.exists(mpath):
        with open(mpath, "r", encoding="utf-8", errors="replace") as f:
            manifest = json.load(f)

    rows = []
    # Curated manifest entries (license/source/polygons/textures already audited).
    for cat_key, category in (("textureSets", "texture"), ("models", "model"),
                              ("importedScans", "scan"), ("skies", "sky")):
        for item in manifest.get(cat_key, []):
            rows.append({
                "asset": item.get("assetId") or item.get("name") or item.get("file", ""),
                "category": category,
                "path": item.get("folder") or item.get("gltfFile") or item.get("file", ""),
                "bytes": 0,
                "polygons": item.get("triangles"),
                "solid": "unknown (cook pending)",
                "texture_max": item.get("textureResolution") or item.get("diskResolution")
                    or item.get("onDiskResolution") or item.get("maxTextureDimension", ""),
                "scale": (str(item.get("localBoundsSizeMeters")) if item.get("localBoundsSizeMeters")
                          else ""),
                "skeleton": "rigged" if item.get("rigged") else "",
                "licence": item.get("license") or manifest.get("licenseDefault", "unknown"),
                "source": item.get("sourcePage") or item.get("source") or item.get("sourceArchive", ""),
                "manifest": True,
            })

    # Rigged + animation + kit assets not always in the manifest.
    for r, ds, fs in os.walk(os.path.join(SRC, "rigged")):
        ds.sort()
        fs.sort()
        for f in fs:
            p = os.path.join(r, f)
            ext = os.path.splitext(f)[1].lower()
            rel = os.path.relpath(p, SRC).replace(os.sep, "/")
            if ext in (".glb", ".gltf", ".fbx", ".blend") or f.endswith(".meta.json"):
                stats = gltf_stats(p) if ext in (".glb", ".gltf") else None
                meta_path = os.path.splitext(p)[0] + ".meta.json"
                meta = {}
                if os.path.exists(meta_path):
                    try:
                        meta = json.load(open(meta_path, "r", encoding="utf-8", errors="replace"))
                    except Exception:
                        meta = {}
                rows.append({
                    "asset": f, "category": "rigged", "path": rel,
                    "bytes": os.path.getsize(p),
                    "polygons": stats["polygons"] if stats else None,
                    "solid": "unknown (cook pending)",
                    "texture_max": (stats["texture_max"] if stats else "") or "",
                    "scale": "",
                    "skeleton": (f"{stats['joints']} joints" if stats and stats["joints"] else
                                 ("rigged" if meta.get("rigged") else "")),
                    "licence": meta.get("license", "user-supplied / verify"),
                    "source": meta.get("source", "rigged character/animal pack"),
                })
    for r, ds, fs in os.walk(os.path.join(SRC, "medieval")):
        for f in sorted(fs):
            p = os.path.join(r, f)
            rows.append({
                "asset": f, "category": "procedural kit",
                "path": os.path.relpath(p, SRC).replace(os.sep, "/"),
                "bytes": os.path.getsize(p), "polygons": "procedural",
                "solid": "closed kit mesh", "texture_max": "4K",
                "scale": "kit bay (see meta)", "skeleton": "",
                "licence": "project", "source": "procedural medieval kit",
            })
    # Remaining assets_src files not already represented by a manifest folder/path.
    known_folders = set()
    for row in rows:
        p = row.get("path", "")
        if p.startswith("assets_src/"):
            parts = p.split("/")
            if len(parts) >= 3:
                known_folders.add("/".join(parts[:3]))
    for r, ds, fs in os.walk(SRC):
        for f in sorted(fs):
            p = os.path.join(r, f)
            rel = os.path.relpath(p, ROOT).replace(os.sep, "/")
            if any(rel.startswith(k + "/") for k in known_folders):
                continue
            # skip raw source animations/quotes handled elsewhere? include them anyway
            ext = os.path.splitext(f)[1].lower()
            if ext in (".fbx", ".zip", ".glb", ".gltf", ".blend", ".hdr", ".exr",
                       ".jpg", ".jpeg", ".png", ".meta.json"):
                stats = gltf_stats(p) if ext in (".glb", ".gltf") else None
                rows.append({
                    "asset": f, "category": "source/other", "path": rel,
                    "bytes": os.path.getsize(p),
                    "polygons": stats["polygons"] if stats else None,
                    "solid": "unknown (cook pending)",
                    "texture_max": (stats["texture_max"] if stats else "") or "",
                    "scale": "", "skeleton": (f"{stats['joints']} joints" if stats and stats["joints"] else ""),
                    "licence": "unknown", "source": "assets_src",
                })

    raw_rows = scan_dir(D_ASSETS, "raw D:\\ASSETS")
    rows.extend(raw_rows)

    out_json = os.path.join(ROOT, "assets_metadata.json")
    with open(out_json, "w", encoding="utf-8") as f:
        json.dump({"root": ROOT, "rows": rows}, f, indent=1, ensure_ascii=False)

    lines = [
        "# Asset Metadata Table", "",
        "Generated by `tools/scan_assets_metadata.py`. Solid/open validation is pending "
        "cook v1; raw archives have unknown polygon/skeleton values until extracted.", "",
        f"Rows: {len(rows)} (assets_src manifest/known + raw D:\\ASSETS).", "",
        "| Asset | Category | Polygons | Solid | Max texture | Scale | Skeleton | Licence | Source / notes |",
        "|---|---|---:|---|---:|---|---|---|---|",
    ]
    def esc(v):
        return str(v if v is not None else "").replace("|", "/").replace("\n", " ")
    for row in rows:
        lines.append("| " + " | ".join([
            esc(row.get("asset", "")), esc(row.get("category", "")),
            esc(row.get("polygons", "") if row.get("polygons") is not None else ""),
            esc(row.get("solid", "")), esc(row.get("texture_max", "")),
            esc(row.get("scale", "")), esc(row.get("skeleton", "")),
            esc(row.get("licence", "")), esc(row.get("source", "")),
        ]) + " |")
    out_md = os.path.join(ROOT, "ASSETS_METADATA.md")
    with open(out_md, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print(f"rows={len(rows)} -> {out_md} + {out_json}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
