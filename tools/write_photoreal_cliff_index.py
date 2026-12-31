#!/usr/bin/env python3
"""Write per-asset meta JSON, manifest.json and INDEX.md for the photoreal cliff pack.

Reads tools/photoreal_cliff_jobs.json + the GLBs / previews in <pack root>.
Run with the TRELLIS venv python (stdlib + struct/json only).
"""
import json
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
JOB_PATH = ROOT / "tools" / "photoreal_cliff_jobs.json"
PACK = Path("D:/ASSETS/cliffs_photoreal")


def glb_info(path):
    data = path.read_bytes()
    jl = struct.unpack_from("<I", data, 12)[0]
    doc = json.loads(data[20:20 + jl].decode("utf-8"))
    prim = doc["meshes"][0]["primitives"][0]
    acc = doc["accessors"][prim["attributes"]["POSITION"]]
    lo, hi = acc["min"], acc["max"]
    tris = doc["accessors"][prim["indices"]]["count"] // 3
    mat = doc.get("materials", [{}])[0]
    pbr = mat.get("pbrMetallicRoughness", {})
    imgs = []
    for im in doc.get("images", []):
        bv = doc["bufferViews"][im["bufferView"]]
        imgs.append({"name": im.get("name", ""), "mime": im.get("mimeType", ""),
                     "bytes": bv["byteLength"]})
    return {
        "attrs": sorted(prim["attributes"].keys()),
        "min": [round(float(v), 4) for v in lo],
        "max": [round(float(v), 4) for v in hi],
        "tris": int(tris),
        "verts": int(doc["accessors"][prim["attributes"]["POSITION"]]["count"]),
        "images": imgs,
        "doubleSided": bool(mat.get("doubleSided", False)),
        "hasNormalMap": "normalTexture" in mat,
        "pbrKeys": sorted(pbr.keys()),
        "glbBytes": path.stat().st_size,
    }


def main():
    jobs = sorted(json.loads(JOB_PATH.read_text(encoding="utf-8")), key=lambda j: j["order"])
    entries = []
    for job in jobs:
        name = job["name"]
        d = PACK / name
        glb = d / f"{name}.glb"
        if not glb.exists() or not (d / f"{name}_preview.png").exists():
            print(f"[index] SKIP incomplete {name}")
            continue
        info = glb_info(glb)
        lo, hi = info["min"], info["max"]
        size = [round(hi[i] - lo[i], 4) for i in range(3)]
        meta = {
            "assetId": name,
            "name": name,
            "order": job["order"],
            "kind": job.get("kind", "cliff"),
            "style": "photoreal CC0 photoscanned cliffs and rocks",
            "source": job["source"],
            "sourceUrl": job["url"],
            "license": job["license"],
            "note": job.get("note", ""),
            "scale": "real-world metres (scanned scale preserved)",
            "axes": "glTF +Y up, front +Z, origin pivot at base contact centre (y=0)",
            "pivot": "base contact centre, min Y = 0",
            "heightMeters": size[1],
            "sizeMeters": size,
            "boundsMin": lo,
            "boundsMax": hi,
            "footprintRadiusMeters": round(max(size[0], size[2]) * 0.5, 4),
            "triangleCount": info["tris"],
            "vertexCount": info["verts"],
            "attributes": info["attrs"],
            "textures": {
                "resolution": 4096,
                "baseColor": "embedded JPEG (diff_4k)",
                "normal": "embedded JPEG, OpenGL +Y convention (nor_gl_4k)",
                "orm": "embedded ARM map: R=AO, G=roughness, B=metallic (wired to metallicRoughness)",
                "images": info["images"],
            },
            "material": {
                "doubleSided": info["doubleSided"],
                "normalMapConvention": "OpenGL (+Y up, green up) single-sourced for every asset in this pack",
                "hasNormalMap": info["hasNormalMap"],
            },
            "collider": {
                "type": "mesh",
                "note": "convex decomposition or trimesh collider; base sits on y=0; sink 0.2-0.5 m on slopes",
            },
            "placement": {
                "pivot": "base contact centre (y=0)",
                "snapGridMeters": 0.5,
                "grounding": "snap pivot to terrain height; for sloped ground sink the base 0.2-0.5 m",
                "scaleRange": "1.0-1.5 for variant sizes",
            },
            "supportTag": "terrain_cliff",
            "preview": f"{name}/{name}_preview.png",
            "files": [
                f"{name}/{name}.glb",
                f"{name}/{name}.meta.json",
                f"{name}/{name}_preview.png",
            ],
        }
        (d / f"{name}.meta.json").write_text(json.dumps(meta, indent=2), encoding="utf-8")
        entries.append(meta)
        print(f"[index] {name}: {info['tris']} tris, size {size}, glb {info['glbBytes'] / 2**20:.1f} MiB")

    manifest = {
        "pack": "cliffs_photoreal",
        "root": str(PACK),
        "source": "Poly Haven CC0 photoscans (https://polyhaven.com, license CC0-1.0)",
        "convention": "glTF 2.0 GLB, +Y up, front +Z, pivot base contact centre y=0, real-world metres, 4k PBR textures embedded",
        "assets": entries,
    }
    (PACK / "manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")

    lines = [
        "# cliffs_photoreal - CC0 photoscanned cliff pack",
        "",
        "Photoreal cliff and rock assets for direct placement in games. Converted from the",
        "Poly Haven CC0 4k scans in `D:/ASSETS/Packs` into single-mesh GLBs with embedded",
        "4k baseColor + normal (OpenGL +Y) + ARM (AO/roughness/metal) textures.",
        "",
        "Conventions: glTF 2.0 GLB, +Y up, front +Z, real-world metres, pivot at base contact",
        "centre (y=0), X/Z centred, backface culling on, single material per asset.",
        "Placement: snap pivot to terrain height; on slopes sink the base 0.2-0.5 m.",
        "Collider: mesh / convex decomposition (not a box).",
        "",
        "| # | Asset | Size (m, x/y/z) | Tris | Notes | Source |",
        "| --- | --- | --- | --- | --- | --- |",
    ]
    for m in entries:
        s = m["sizeMeters"]
        lines.append(f"| {m['order']} | `{m['name']}` | {s[0]} x {s[1]} x {s[2]} | {m['triangleCount']} | "
                     f"{m['note']} | {m['source']} |")
    (PACK / "INDEX.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"[index] wrote manifest.json + INDEX.md ({len(entries)} assets)")


if __name__ == "__main__":
    main()
