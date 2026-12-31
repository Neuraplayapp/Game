#!/usr/bin/env python3
"""Post-flip already-baked GLBs for jobs flagged orientation=flip or flipVertical.

Runs with the TRELLIS.2 venv python (needs numpy + trimesh):
    D:/tools/trellis2/venv/Scripts/python.exe tools/glb_postflip.py [out_root]

yaw 180 about Y   -> front/back swap, base stays on y=0 (model centred on X/Z).
pitch 180 about Z -> vertical flip (blade-down reference becomes blade-up), then
                     re-centred on X/Z and re-grounded so min Y == 0.
Idempotent: meta.orientationCheck.postFlipApplied guards against double flips.
"""
import json
import sys
from pathlib import Path

import numpy as np
import trimesh

ROOT = Path(__file__).resolve().parent.parent
ROT_Y = np.array([[-1.0, 0, 0, 0], [0, 1.0, 0, 0], [0, 0, -1.0, 0], [0, 0, 0, 1.0]])
ROT_Z = np.array([[-1.0, 0, 0, 0], [0, -1.0, 0, 0], [0, 0, 1.0, 0], [0, 0, 0, 1.0]])


def main():
    out_root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("D:/ASSETS/trellis_assets")
    jobs = json.loads((ROOT / "tools" / "trellis_jobs.json").read_text(encoding="utf-8"))
    done = 0
    for job in sorted(jobs, key=lambda j: j.get("order", 9999)):
        want_flip = job.get("orientation") == "flip"
        want_vert = bool(job.get("flipVertical"))
        if not (want_flip or want_vert):
            continue
        name = job["name"]
        d = out_root / job["group"] / name
        glb = d / f"{name}.glb"
        meta_p = d / f"{name}.meta.json"
        if not (glb.exists() and meta_p.exists()):
            print(f"[flip] SKIP missing {name}")
            continue
        meta = json.loads(meta_p.read_text(encoding="utf-8"))
        oc = meta.get("orientationCheck", {})
        if oc.get("postFlipApplied"):
            print(f"[flip] skip already flipped {name}")
            continue
        m = trimesh.load(str(glb), force="mesh")
        if want_vert:
            m.apply_transform(ROT_Z)
            lo, hi = m.bounds
            m.apply_translation([-(lo[0] + hi[0]) * 0.5, -lo[1], -(lo[2] + hi[2]) * 0.5])
        else:
            m.apply_transform(ROT_Y)
        m._cache.clear()
        _ = m.vertex_normals
        m.export(str(glb))

        m2 = trimesh.load(str(glb), force="mesh")
        lo, hi = m2.bounds
        size = (hi - lo).tolist()
        h = float(meta["heightMeters"])
        assert abs(lo[1]) < 2e-2, f"{name}: base not grounded minY={lo[1]:.4f}"
        assert abs((hi[1] - lo[1]) - h) < 2e-2, f"{name}: height changed {hi[1] - lo[1]:.4f} != {h}"
        cx, cz = 0.5 * (lo[0] + hi[0]), 0.5 * (lo[2] + hi[2])
        assert abs(cx) < 2e-2 and abs(cz) < 2e-2, f"{name}: pivot off centre ({cx:.4f},{cz:.4f})"

        oc["postFlipApplied"] = True
        oc["postFlipKind"] = "vertical180Z" if want_vert else "yaw180Y"
        meta["orientationCheck"] = oc
        meta["sizeMeters"] = [round(float(v), 4) for v in size]
        meta["boundsMin"] = [round(float(v), 4) for v in lo]
        meta["boundsMax"] = [round(float(v), 4) for v in hi]
        meta["footprintRadiusMeters"] = round(float(max(size[0], size[2]) * 0.5), 4)
        meta["triangleCount"] = int(len(m2.faces))
        meta["vertexCount"] = int(len(m2.vertices))
        meta_p.write_text(json.dumps(meta, indent=2), encoding="utf-8")
        print(f"[flip] {name}: {'vertical180Z' if want_vert else 'yaw180Y'} ok tris={len(m2.faces)} size={np.round(size, 3).tolist()}")
        done += 1
    print(f"[flip] {done} GLB(s) post-flipped")


if __name__ == "__main__":
    main()
