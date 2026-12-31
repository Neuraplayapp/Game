#!/usr/bin/env python3
"""Inventory user-supplied scan archives extracted into assets_src/imported_scans/.

Writes <id>.meta.json sidecars beside each glTF scan and records every asset
(source archive, license note, format, triangle count, texture resolutions,
normal-map convention) in assets_src/ASSETS_MANIFEST.json. Raw geometry and
textures stay gitignored; only metadata is tracked.
"""
import json
import os
import struct
import sys

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCANS_ROOT = os.path.join(ROOT, "assets_src", "imported_scans")
MANIFEST = os.path.join(ROOT, "assets_src", "ASSETS_MANIFEST.json")

ARCHIVE_MAP = {
    "half_timbered_pack_1": "half_timbered_pack_1_gltf.zip",
    "eastnor_castle": "eastnor_castle_gltf.zip",
    "mar_saba_monastery": "mar_saba_monastery_gltf.zip",
    "st_giles_cripplegate": "st_giles_cripplegate_gltf.zip",
    "banquet_wjojcfp": "medieval_banquet_high.zip (FBX converted with tools/fbx_to_glb.py + Blender 5.3)",
    "banquet_wd5ffbnaa": "medieval_banquet_high.zip (FBX converted with tools/fbx_to_glb.py + Blender 5.3)",
    "banquet_ukqocheaw": "medieval_banquet_high.zip (FBX converted with tools/fbx_to_glb.py + Blender 5.3)",
}


def read_gltf_json(path):
    """Return the glTF JSON dict for .gltf or .glb files."""
    if path.lower().endswith(".glb"):
        with open(path, "rb") as f:
            magic, _ver, _length = struct.unpack("<4sII", f.read(12))
            if magic != b"glTF":
                raise ValueError("not a GLB file: " + path)
            chunk_len, _chunk_type = struct.unpack("<II", f.read(8))
            return json.loads(f.read(chunk_len).decode("utf-8"))
    return json.load(open(path, encoding="utf-8"))

SKIPPED = [{
    "archive": "medieval_banquet_high.zip",
    "status": "skipped (inspection only)",
    "reason": ("Archive contains no glTF/GLB: 147 FBX meshes + 695 JPG textures (679 at 4K, 8 at 3K, "
               "8 at 2K), 1035.2 MB uncompressed, 77 hash-named folders, no LODs. The runtime glTF "
               "loader cannot parse FBX; converting 147 FBX via Blender is out of scope for this pass."),
    "uncompressedRgba8VramIfAllDecoded": ("~42.4 GiB (679 x 4096^2 x 4 B) without mips, ~56 GiB with "
                                           "mips -> far above GPU budget even if converted."),
    "triCount": "not parsed (FBX); needs Blender conversion or an FBX importer.",
}]


def main():
    m = json.load(open(MANIFEST, encoding="utf-8"))
    m.setdefault("sources", {})["sketchfab_fab"] = {
        "note": ("User-supplied archives extracted into gitignored assets_src/imported_scans/; "
                 "raw geometry/textures are never committed."),
    }
    scans = []
    for name in sorted(os.listdir(SCANS_ROOT)):
        d = os.path.join(SCANS_ROOT, name)
        if not os.path.isdir(d):
            continue
        gl = [f for f in os.listdir(d) if f.endswith(".gltf") or f.endswith(".glb")]
        if not gl:
            continue
        gp = os.path.join(d, gl[0])
        j = read_gltf_json(gp)
        tris = 0
        prims = 0
        for me in j.get("meshes", []):
            for p in me.get("primitives", []):
                prims += 1
                if "indices" in p:
                    tris += j["accessors"][p["indices"]]["count"] // 3
                elif "POSITION" in p.get("attributes", {}):
                    tris += j["accessors"][p["attributes"]["POSITION"]]["count"] // 3
        tex = []
        for im in j.get("images", []):
            uri = im.get("uri", "").replace("\\", "/")
            fp = os.path.join(d, uri)
            dims = None
            if os.path.exists(fp):
                try:
                    with Image.open(fp) as img:
                        dims = list(img.size)
                except Exception:
                    pass
            tex.append({"file": uri, "bytes": os.path.getsize(fp) if os.path.exists(fp) else 0, "dims": dims})
        has_normal = any("normal" in t["file"].lower() or "nor_" in t["file"].lower() for t in tex)
        has_orm = any("orm" in t["file"].lower() or "arm" in t["file"].lower() for t in tex)
        max_dim = max([max(t["dims"]) for t in tex if t["dims"]] or [0])
        meta = {
            "colliderType": "mesh", "mass": 0.0, "friction": 0.85, "restitution": 0.02,
            "destructible": False, "snapGridMeters": 1.0, "supportTag": "terrain",
            "breakStageAssetId": "",
            "material": {"porosity": 0.0, "pomScaleOverride": -1.0, "isFoliageOrFabric": False},
        }
        meta_path = os.path.join(d, name + ".meta.json")
        with open(meta_path, "w", encoding="utf-8") as f:
            json.dump(meta, f, indent=2)
        entry = {
            "assetId": name,
            "name": name,
            "runtimeName": "scan_" + name,
            "folder": "assets_src/imported_scans/" + name,
            "sourceArchive": ARCHIVE_MAP.get(name, ""),
            "license": "user-supplied (verify before redistribution; folder is gitignored)",
            "format": "glTF 2.0 (Sketchfab/FAB auto-conversion of FBX/OBJ scan)",
            "gltfFile": "assets_src/imported_scans/" + name + "/" + gl[0],
            "metaFile": "assets_src/imported_scans/" + name + "/" + name + ".meta.json",
            "triangles": tris,
            "primitives": prims,
            "materials": len(j.get("materials", [])),
            "textures": len(tex),
            "maxTextureDimension": max_dim,
            "normalConvention": ("OpenGL/DirectX unknown (author Normal.png; verify)" if has_normal
                                 else "no normal map (baseColor only, KHR_materials_unlit)"),
            "hasOrm": has_orm,
            "textureFiles": tex,
            "notes": ("Raw files gitignored; runtime uploads capped by maxTextureUploadSize, "
                      "triangles by maxImportedTriangles (meshopt_simplify)."),
        }
        scans.append(entry)
        print(name, "tris", tris, "prims", prims, "mats", len(j.get("materials", [])),
              "tex", len(tex), "maxDim", max_dim, "normal", has_normal, "orm", has_orm)
    m["importedScans"] = scans
    m["importedScansSkipped"] = SKIPPED
    m["banquetConversion"] = {
        "tool": "tools/fbx_to_glb.py (Blender 5.3 headless FBX import -> Principled BSDF rebuild -> GLB export, 4K textures kept)",
        "converted": [s["assetId"] for s in scans if s["assetId"].startswith("banquet_")],
        "sourceArchive": "medieval_banquet_high.zip (147 FBX / 70 folders; LOD0..LOD3 variants per folder; 695 JPG maps)",
        "note": ("Only a curated subset is converted on demand via the Zip/FBX browser; "
                 "the full archive would need ~56 GiB decoded RGBA8 VRAM."),
    }
    with open(MANIFEST, "w", encoding="utf-8") as f:
        json.dump(m, f, indent=2)
    print("manifest updated: importedScans", len(scans))
    return 0


if __name__ == "__main__":
    sys.exit(main())
