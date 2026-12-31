#!/usr/bin/env python3
"""Download real CC0 4K prop models from Poly Haven into assets_src/models/<id>/.

Every downloaded file is recorded in assets_src/ASSETS_MANIFEST.json with the
exact source URL, asset id, license, triangle count, texture resolution and
normal-map convention (Poly Haven glTF ships nor_gl = OpenGL +Y). A .meta.json
sidecar with collider/physics/material data is written beside each model.
Existing files are never overwritten.
"""
import hashlib
import json
import os
import sys
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MODELS_DIR = os.path.join(ROOT, "assets_src", "models")
MANIFEST = os.path.join(ROOT, "assets_src", "ASSETS_MANIFEST.json")
API = "https://api.polyhaven.com/files/"

# id -> metadata for the sandbox showcase props. All Poly Haven assets are CC0.
MODELS = [
    {
        "id": "wine_barrel_01",
        "display": "Wine Barrel 01",
        "role": "wooden barrel / wine cask (courtyard + keep interior, dynamic)",
        "meta": {
            "colliderType": "box", "mass": 32.0, "friction": 0.55, "restitution": 0.06,
            "destructible": True, "snapGridMeters": 0.5, "supportTag": "prop",
            "breakStageAssetId": "",
            "material": {"porosity": 0.30, "pomScaleOverride": -1.0, "isFoliageOrFabric": False},
        },
        "destructible": True,
    },
    {
        "id": "treasure_chest",
        "display": "Treasure Chest",
        "role": "wooden chest / supply crate (courtyard supply cluster, dynamic)",
        "meta": {
            "colliderType": "box", "mass": 40.0, "friction": 0.60, "restitution": 0.04,
            "destructible": True, "snapGridMeters": 0.5, "supportTag": "prop",
            "breakStageAssetId": "",
            "material": {"porosity": 0.10, "pomScaleOverride": -1.0, "isFoliageOrFabric": False},
        },
        "destructible": True,
    },
    {
        "id": "Lantern_01",
        "display": "Lantern 01",
        "role": "iron / hurricane lantern (flanking stone_wall_door + keep interior)",
        "meta": {
            "colliderType": "box", "mass": 2.5, "friction": 0.50, "restitution": 0.08,
            "destructible": False, "snapGridMeters": 0.5, "supportTag": "prop",
            "breakStageAssetId": "",
            "material": {"porosity": 0.0, "pomScaleOverride": -1.0, "isFoliageOrFabric": False},
        },
        "destructible": False,
    },
    {
        "id": "boulder_01",
        "display": "Boulder 01",
        "role": "rock / boulder (framing ridge cave mouth, static)",
        "meta": {
            "colliderType": "convex", "mass": 900.0, "friction": 0.85, "restitution": 0.02,
            "destructible": False, "snapGridMeters": 1.0, "supportTag": "terrain",
            "breakStageAssetId": "",
            "material": {"porosity": 0.0, "pomScaleOverride": -1.0, "isFoliageOrFabric": False},
        },
        "destructible": False,
    },
    {
        "id": "fern_02",
        "display": "Fern 02",
        "role": "fern / foliage cutout (stone edges + cave mouth, alpha cutout)",
        "meta": {
            "colliderType": "box", "mass": 0.0, "friction": 0.8, "restitution": 0.0,
            "destructible": False, "snapGridMeters": 0.5, "supportTag": "prop",
            "breakStageAssetId": "",
            "material": {"porosity": 0.0, "pomScaleOverride": -1.0, "isFoliageOrFabric": True},
        },
        "destructible": False,
    },
    {
        "id": "folding_wooden_stool",
        "display": "Folding Wooden Stool",
        "role": "medieval wooden stool (keep interior / doorway, dynamic)",
        "meta": {
            "colliderType": "box", "mass": 5.0, "friction": 0.55, "restitution": 0.05,
            "destructible": True, "snapGridMeters": 0.5, "supportTag": "prop",
            "breakStageAssetId": "",
            "material": {"porosity": 0.0, "pomScaleOverride": -1.0, "isFoliageOrFabric": False},
        },
        "destructible": True,
    },
]


def fetch_json(url):
    req = urllib.request.Request(url, headers={"User-Agent": "vk_triangle-asset-fetch"})
    with urllib.request.urlopen(req, timeout=60) as r:
        return json.loads(r.read().decode("utf-8"))


def download(url, dest):
    if os.path.exists(dest) and os.path.getsize(dest) > 0:
        return False
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    tmp = dest + ".part"
    req = urllib.request.Request(url, headers={"User-Agent": "vk_triangle-asset-fetch"})
    with urllib.request.urlopen(req, timeout=300) as r, open(tmp, "wb") as f:
        while True:
            chunk = r.read(1 << 20)
            if not chunk:
                break
            f.write(chunk)
    os.replace(tmp, dest)
    return True


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def gltf_stats(gltf_path):
    """Triangles + local-space bounds from the downloaded glTF JSON."""
    g = json.load(open(gltf_path, encoding="utf-8"))
    tris = 0
    mn = [1e30, 1e30, 1e30]
    mx = [-1e30, -1e30, -1e30]
    index_accessors = set()
    for m in g.get("meshes", []):
        for p in m.get("primitives", []):
            if "indices" in p:
                index_accessors.add(p["indices"])
                tris += g["accessors"][p["indices"]]["count"] // 3
            elif "POSITION" in p.get("attributes", {}):
                tris += g["accessors"][p["attributes"]["POSITION"]]["count"] // 3
            pa = g["accessors"][p.get("attributes", {}).get("POSITION", -1)] if "POSITION" in p.get("attributes", {}) else None
            if pa and "min" in pa and "max" in pa:
                for i in range(3):
                    mn[i] = min(mn[i], pa["min"][i])
                    mx[i] = max(mx[i], pa["max"][i])
    size = [round(mx[i] - mn[i], 3) for i in range(3)] if mx[0] > mn[0] else [0, 0, 0]
    return tris, size, [round(v, 3) for v in mn], [round(v, 3) for v in mx]


def main():
    manifest = {"version": 1, "licenseDefault": "CC0-1.0", "sources": {}, "textureSets": []}
    if os.path.exists(MANIFEST):
        try:
            manifest = json.load(open(MANIFEST, encoding="utf-8"))
        except Exception:
            pass
    manifest.setdefault("version", 1)
    manifest["licenseDefault"] = "CC0-1.0"
    manifest.setdefault("sources", {})
    manifest.setdefault("models", [])
    manifest["sources"]["polyhaven"] = {
        "site": "https://polyhaven.com",
        "api": "https://api.polyhaven.com",
        "license": "CC0-1.0 (https://polyhaven.com/license)",
    }

    existing = {m.get("assetId"): m for m in manifest["models"]}
    ok_all = True
    for spec in MODELS:
        asset_id = spec["id"]
        out_dir = os.path.join(MODELS_DIR, asset_id)
        os.makedirs(out_dir, exist_ok=True)
        entry = existing.get(asset_id, {})
        entry.update({
            "assetId": asset_id,
            "name": spec["display"],
            "role": spec["role"],
            "folder": f"assets_src/models/{asset_id}",
            "source": "4K CC0 (Poly Haven)",
            "sourcePage": f"https://polyhaven.com/a/{asset_id}",
            "license": "CC0-1.0",
            "normalConvention": "OpenGL +Y (nor_gl)",
            "files": {},
        })
        try:
            files = fetch_json(API + asset_id)
        except Exception as e:
            entry["status"] = "failed"
            entry["error"] = str(e)
            print(f"[models] {asset_id}: files API failed: {e}", flush=True)
            ok_all = False
            manifest["models"] = [m for m in manifest["models"] if m.get("assetId") != asset_id]
            manifest["models"].append(entry)
            continue

        g = files.get("gltf", {})
        pick = None
        for res in ("4k", "2k", "1k", "8k"):
            e = g.get(res, {}).get("gltf")
            if e and "url" in e:
                pick = (res, e)
                break
        if not pick:
            entry["status"] = "missing_gltf"
            print(f"[models] {asset_id}: no glTF entry", flush=True)
            ok_all = False
            manifest["models"] = [m for m in manifest["models"] if m.get("assetId") != asset_id]
            manifest["models"].append(entry)
            continue
        res, e = pick
        entry["gltfResolution"] = res
        gltf_name = os.path.basename(e["url"])
        gltf_dest = os.path.join(out_dir, gltf_name)
        local_files = []
        try:
            fresh = download(e["url"], gltf_dest)
            local_files.append({"path": os.path.relpath(gltf_dest, ROOT).replace("\\", "/"),
                                "url": e["url"], "bytes": os.path.getsize(gltf_dest), "downloadedNow": fresh})
            for rel, inc in sorted(e.get("include", {}).items()):
                dest = os.path.join(out_dir, rel.replace("/", os.sep))
                fresh = download(inc["url"], dest)
                local_files.append({"path": os.path.relpath(dest, ROOT).replace("\\", "/"),
                                    "url": inc["url"], "bytes": os.path.getsize(dest), "downloadedNow": fresh})
                print(f"[models] {asset_id}/{rel}: {'downloaded' if fresh else 'present'} {os.path.getsize(dest)} bytes", flush=True)
            entry["status"] = "ok"
        except Exception as ex:
            entry["status"] = "failed"
            entry["error"] = str(ex)
            print(f"[models] {asset_id}: download FAILED {ex}", flush=True)
            ok_all = False
            continue

        entry["gltfFile"] = os.path.relpath(gltf_dest, ROOT).replace("\\", "/")
        entry["files"] = local_files
        tris, size, mn, mx = gltf_stats(gltf_dest)
        entry["triangles"] = tris
        entry["localBoundsSizeMeters"] = size
        entry["localBoundsMin"] = mn
        entry["localBoundsMax"] = mx
        # Normal map convention: which nor_* texture is referenced by the glTF/json.
        names = " ".join(os.path.basename(f["path"]) for f in local_files)
        if "nor_gl" in names:
            entry["normalConvention"] = "OpenGL +Y (nor_gl)"
        elif "nor_dx" in names:
            entry["normalConvention"] = "DirectX -Y (nor_dx)"
        entry["textureFiles"] = [os.path.basename(f["path"]) for f in local_files
                                 if os.path.splitext(f["path"])[1].lower() in (".jpg", ".png", ".jpeg", ".tga")]
        entry["textureResolution"] = 4096 if any("_4k" in n for n in entry["textureFiles"]) else (
            2048 if any("_2k" in n for n in entry["textureFiles"]) else 0)
        entry["hasAlphaTexture"] = any("alpha" in n.lower() for n in entry["textureFiles"])

        # .meta.json sidecar beside the model.
        meta_path = os.path.join(out_dir, asset_id + ".meta.json")
        meta = dict(spec["meta"])
        with open(meta_path, "w", encoding="utf-8") as f:
            json.dump(meta, f, indent=2)
        entry["metaFile"] = os.path.relpath(meta_path, ROOT).replace("\\", "/")
        print(f"[models] {asset_id}: tris={tris} size={size} textures={entry['textureFiles']} alpha={entry['hasAlphaTexture']}", flush=True)

        manifest["models"] = [m for m in manifest["models"] if m.get("assetId") != asset_id]
        manifest["models"].append(entry)
        manifest["models"].sort(key=lambda m: m.get("assetId", ""))
        with open(MANIFEST, "w", encoding="utf-8") as f:
            json.dump(manifest, f, indent=2)

    print("ALL_OK" if ok_all else "PARTIAL")
    return 0 if ok_all else 1


if __name__ == "__main__":
    sys.exit(main())
