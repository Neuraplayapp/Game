#!/usr/bin/env python3
"""Download CC0 4K PBR sets from Poly Haven into assets_src/textures/.

Every file is recorded in assets_src/ASSETS_MANIFEST.json with its exact
source URL, asset id, license, on-disk resolution and normal convention.
Existing files are never overwritten. If a download fails the slot is marked
"fallback" in the manifest so the runtime can synthesise a procedural set.
"""
import hashlib
import json
import os
import sys
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TEX_DIR = os.path.join(ROOT, "assets_src", "textures")
MANIFEST = os.path.join(ROOT, "assets_src", "ASSETS_MANIFEST.json")
API = "https://api.polyhaven.com/files/"

# folder -> (polyhaven asset id, display name, map key -> output file name)
SETS = [
    ("cobblestone", "cobblestone_floor_08", "Cobblestone Floor 08"),
    ("ashlar_stone", "castle_wall_slates", "Castle Wall Slates"),
    ("aged_oak", "old_wood_floor", "Old Wood Floor"),
    ("slate_roof", "roof_slates_02", "Roof Slates 02"),
    ("terrain_ground", "brown_mud_leaves_01", "Brown Mud Leaves 01"),
    ("mossy_cliff", "mossy_rock", "Mossy Rock"),
]
# map role -> (polyhaven key, output filename, colour space, normal convention)
MAPS = [
    ("albedo", "Diffuse", "albedo.jpg", "srgb", ""),
    ("normal", "nor_gl", "normal.jpg", "linear", "OpenGL +Y"),
    ("roughness", "Rough", "roughness.jpg", "linear", ""),
    ("ao", "AO", "ao.jpg", "linear", ""),
    ("height", "Displacement", "height.jpg", "linear", ""),
]


def fetch_json(url):
    req = urllib.request.Request(url, headers={"User-Agent": "vk_triangle-asset-fetch"})
    with urllib.request.urlopen(req, timeout=60) as r:
        return json.loads(r.read().decode("utf-8"))


def download(url, dest):
    if os.path.exists(dest) and os.path.getsize(dest) > 0:
        return False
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
    manifest.setdefault("textureSets", [])
    manifest["sources"]["polyhaven"] = {
        "site": "https://polyhaven.com",
        "api": "https://api.polyhaven.com",
        "license": "CC0-1.0 (https://polyhaven.com/license)",
    }

    existing = {s["folder"]: s for s in manifest["textureSets"]}
    ok_all = True
    for folder, asset_id, name in SETS:
        out_dir = os.path.join(TEX_DIR, folder)
        os.makedirs(out_dir, exist_ok=True)
        entry = {
            "folder": f"assets_src/textures/{folder}",
            "assetId": asset_id,
            "name": name,
            "source": "4K CC0 (Poly Haven)",
            "sourcePage": f"https://polyhaven.com/a/{asset_id}",
            "license": "CC0-1.0",
            "normalConvention": "OpenGL +Y (nor_gl)",
            "diskResolution": 4096,
            "files": {},
        }
        try:
            files = fetch_json(API + asset_id)
        except Exception as e:
            print(f"[fetch] {asset_id}: metadata failed: {e}", flush=True)
            entry["source"] = "fallback (download failed)"
            entry["error"] = str(e)
            manifest["textureSets"] = [s for s in manifest["textureSets"] if s["folder"] != entry["folder"]]
            existing[folder] = entry
            ok_all = False
            continue

        for role, ph_key, fname, colorspace, nconv in MAPS:
            dest = os.path.join(out_dir, fname)
            info = entry["files"].setdefault(role, {})
            info.update({"file": fname, "colorSpace": colorspace, "normalConvention": nconv})
            ph = files.get(ph_key, {})
            pick = None
            for res in ("4k",):
                for fmt in ("jpg", "png"):
                    e = ph.get(res, {}).get(fmt)
                    if e and "url" in e:
                        pick = (res, fmt, e)
                        break
                if pick:
                    break
            if not pick:
                info["status"] = "missing"
                continue
            res, fmt, e = pick
            info.update({"status": "pending", "url": e["url"], "format": fmt, "expectedBytes": e.get("size")})
            try:
                fresh = download(e["url"], dest)
                size = os.path.getsize(dest)
                info.update({
                    "status": "ok",
                    "bytes": size,
                    "sha256": sha256(dest),
                    "downloadedNow": fresh,
                })
                print(f"[fetch] {folder}/{fname}: {'downloaded' if fresh else 'present'} {size} bytes", flush=True)
            except Exception as ex:
                info.update({"status": "failed", "error": str(ex)})
                print(f"[fetch] {folder}/{fname}: FAILED {ex}", flush=True)
                ok_all = False
        manifest["textureSets"] = [s for s in manifest["textureSets"] if s["folder"] != entry["folder"]]
        manifest["textureSets"].append(entry)
        manifest["textureSets"].sort(key=lambda s: s["folder"])
        with open(MANIFEST, "w", encoding="utf-8") as f:
            json.dump(manifest, f, indent=2)

    print("ALL_OK" if ok_all else "PARTIAL")
    return 0 if ok_all else 1


if __name__ == "__main__":
    sys.exit(main())
