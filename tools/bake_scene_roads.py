"""Bake the castle-road cobble road into hand-saved scenes without a generator.

Covers the two scene files that are not written by a generator script:
  - projects/templates/gothic_cathedral.scene.json: approach road from the
    spawn to the cathedral door.
  - projects/worlds/singleplayer_keep_courtyard.scene.json: replaces the flat
    cobble_slab approach strip with the baked road (the template is rebuilt by
    tools/gen_kit_templates.py; this keeps the saved world matching it).

Same road as tools/gen_castle_town.py (see tools/road_bake.py): overlapping
zzzz_floor_cobble tiles, mud body + grass shoulder paintLayer ops. Run:
  python tools/bake_scene_roads.py
"""
import json
import os
import random

import road_bake

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FLAT = lambda x, z: 0.0

SPECS = [
    {
        "path": os.path.join(ROOT, "projects", "templates", "gothic_cathedral.scene.json"),
        "name": "gothic_cathedral approach",
        "ctrl": [(-1.0, 18.4), (-0.92, 15.6), (-1.08, 12.8), (-0.95, 10.0), (-1.0, 7.4),
                 (-1.0, 6.25)],
        "replace_slabs": False,
        "seed": 9191,
    },
    {
        "path": os.path.join(ROOT, "projects", "worlds", "singleplayer_keep_courtyard.scene.json"),
        "name": "singleplayer keep approach",
        "ctrl": [(-1.0, 17.4), (-0.9, 15.0), (-1.1, 12.6), (-0.95, 10.4), (-1.0, 8.9)],
        "replace_slabs": True,
        "seed": 5151,
    },
]


def bake(spec):
    path = spec["path"]
    doc = json.load(open(path, encoding="utf-8"))
    custom = doc.setdefault("customAssets", [])
    # asset id of the floor_cobble road pack in this scene (add if missing)
    road_id = None
    for ca in custom:
        if "zzzz_floor_cobble" in ca["sourcePath"].replace("\\", "/"):
            road_id = ca["assetId"]
            break
    if road_id is None:
        road_id = road_bake.ROAD_ASSET_ID
        custom.append({"assetId": road_id, "sourcePath": road_bake.ROAD_ASSET_SRC,
                       "metaPath": road_bake.ROAD_ASSET_META, "unitScale": 1.0})
    road_srcs = {ca["assetId"] for ca in custom
                 if "zzzz_floor_cobble" in ca["sourcePath"].replace("\\", "/")}
    # idempotent: drop any road tiles baked by an earlier run
    instances = [i for i in doc.get("instances", []) if i.get("assetId") not in road_srcs]
    if spec["replace_slabs"]:
        # the old flat approach strip outside the gate (z > 8.5, x ~ -1, y 0.05)
        kept = []
        for i in instances:
            t = i.get("transform", [])
            old_slab = (i.get("assetId") == 3011 and len(t) >= 15 and abs(t[12] + 1.0) < 0.5
                        and 8.5 < t[14] < 16.0 and abs(t[13] - 0.05) < 0.02)
            if not old_slab:
                kept.append(i)
        instances = kept
    ops = doc.get("csgOps", [])
    if ops:
        raise SystemExit("%s: expected no pre-existing csgOps, found %d" % (path, len(ops)))
    next_id = max([int(i["id"]) for i in instances] + [1000]) + 1
    road_path = road_bake.RoadPath(spec["ctrl"])

    def add_tile(x, y, z, ry, rx, rz, sx, sy, sz):
        nonlocal next_id
        instances.append({
            "id": str(next_id),
            "assetId": road_id,
            "transform": road_bake_mat(x, y, z, ry, rx, rz, sx, sy, sz),
            "anchored": True,
            "materialOverrideId": -1,
            "physicsState": {"linearVelocity": [0, 0, 0], "angularVelocity": [0, 0, 0],
                             "sleeping": True, "awake": False},
        })
        next_id += 1

    tiles = road_bake.lay_road(road_path, FLAT, add_tile, start_pad=0.45, end_pad=0.45,
                               lift_margin=-1.0)
    road_bake.road_paint(road_path, ops, FLAT, random.Random(spec["seed"]))
    road_bake.continuity_check(spec["name"], road_path, tiles, FLAT)
    doc["instances"] = instances
    doc["csgOps"] = ops
    json.dump(doc, open(path, "w", encoding="utf-8"), indent=2)
    print("baked", path, "road tiles", len(tiles), "paint ops", len(ops),
          "total instances", len(instances))


def road_bake_mat(x, y, z, ry, rx, rz, sx, sy, sz):
    """Column-major transform: Ry(ry) * Rx(rx) * Rz(rz), scale, translate."""
    import math
    cry, sry = math.cos(math.radians(ry)), math.sin(math.radians(ry))
    crx, srx = math.cos(math.radians(rx)), math.sin(math.radians(rx))
    crz, srz = math.cos(math.radians(rz)), math.sin(math.radians(rz))
    a = [[cry, 0.0, sry], [0.0, 1.0, 0.0], [-sry, 0.0, cry]]
    b = [[1.0, 0.0, 0.0], [0.0, crx, -srx], [0.0, srx, crx]]
    c = [[crz, -srz, 0.0], [srz, crz, 0.0], [0.0, 0.0, 1.0]]
    ab = [[sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)] for i in range(3)]
    r = [[sum(ab[i][k] * c[k][j] for k in range(3)) for j in range(3)] for i in range(3)]
    out = []
    for j, s in enumerate((sx, sy, sz)):
        for i in range(3):
            v = r[i][j] * s
            out.append(0.0 if abs(v) < 1e-12 else v)
        out.append(0.0)
    out += [x, y, z, 1.0]
    return out


if __name__ == "__main__":
    for spec in SPECS:
        bake(spec)
