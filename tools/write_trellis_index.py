#!/usr/bin/env python3
"""Write manifest.json + INDEX.md + per-group index for the TRELLIS asset drop.

Scans <out_root>/<group>/<name>/<name>.meta.json (order from tools/trellis_jobs.json).
"""
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def main():
    out_root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("D:/ASSETS/trellis_assets")
    jobs_path = Path(sys.argv[2]) if len(sys.argv) > 2 else ROOT / "tools" / "trellis_jobs.json"
    jobs = sorted(json.loads(jobs_path.read_text(encoding="utf-8")), key=lambda j: j.get("order", 9999))

    entries = []
    groups = {}
    for job in jobs:
        d = out_root / job["group"] / job["name"]
        meta_p = d / f"{job['name']}.meta.json"
        glb = d / f"{job['name']}.glb"
        prev = d / f"{job['name']}_preview.png"
        if not (meta_p.exists() and glb.exists() and prev.exists()):
            print(f"[index] SKIP incomplete {job['name']}")
            continue
        meta = json.loads(meta_p.read_text(encoding="utf-8"))
        entries.append(meta)
        groups.setdefault(job["group"], []).append(meta)

    manifest = {
        "pack": out_root.name,
        "root": str(out_root),
        "source": "Microsoft TRELLIS image-to-3D (local, MIT) from SD3.5 reference images; see project docs/TRELLIS.md",
        "convention": "glTF 2.0 GLB, +Y up, front +Z, pivot base contact centre y=0, real-world metres, embedded 2048 px baked albedo, metallic/roughness PBR factors",
        "assets": [
            {
                "order": m.get("order"), "assetId": m["assetId"], "group": m["group"], "kind": m["kind"],
                "slot": m.get("slot", ""), "heightMeters": m["heightMeters"], "sizeMeters": m["sizeMeters"],
                "triangleCount": m["triangleCount"], "textureSize": m["textureSize"],
                "collider": m["collider"], "preview": f"{m['group']}/{m['assetId']}/{m['assetId']}_preview.png",
            }
            for m in entries
        ],
    }
    (out_root / "manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")

    lines = [
        f"# {out_root.name} - TRELLIS image-to-3D asset drop",
        "",
        "Ordered game-ready GLB assets generated from reference images: SD3.5 medium",
        "text-to-image -> Microsoft TRELLIS image-to-3D -> 2048 px albedo bake.",
        "",
        "Conventions: glTF 2.0 GLB, +Y up, front +Z, real-world metres, pivot at base contact",
        "centre (y=0). Each asset folder holds <name>.glb, <name>.meta.json, 4 view PNGs,",
        "<name>_preview.png (2x2 sheet) and the 640 px per-view renders.",
        "Group folders hold _sheet.png (contact sheet). refs/ holds the reference images.",
        "",
    ]
    for g, ms in groups.items():
        lines.append(f"## {g} ({len(ms)})")
        lines.append("")
        lines.append("| # | Asset | Slot | Size m (x/y/z) | Tris | Texture |")
        lines.append("| --- | --- | --- | --- | --- | --- |")
        for m in ms:
            s = m["sizeMeters"]
            lines.append(f"| {m.get('order')} | `{m['assetId']}` | {m.get('slot', '')} | "
                         f"{s[0]} x {s[1]} x {s[2]} | {m['triangleCount']} | {m['textureSize']} px |")
        lines.append("")
    (out_root / "INDEX.md").write_text("\n".join(lines), encoding="utf-8")
    print(f"[index] wrote manifest.json + INDEX.md ({len(entries)} assets, {len(groups)} groups)")


if __name__ == "__main__":
    main()
