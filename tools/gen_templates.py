#!/usr/bin/env python3
"""Generates the four fundamental Slice 4.5 scene templates under
projects/templates/: empty_flat, keep_courtyard, banquet_table, village_ruins.
Instances only reference procedural kit assets (3001-3011) and the always-loaded
Poly Haven props (4000-4005) so every template loads without optional scans."""
import json
import math
import os

OUT_DIR = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                       'projects', 'templates')

# Kit asset ids
FOUNDATION, WALL, WALL_DOOR, WALL_WINDOW, PILLAR = 3001, 3002, 3003, 3004, 3005
WOOD_FLOOR, BEAM, STAIRS, ROOF, BATTLEMENT, COBBLE = 3006, 3007, 3008, 3009, 3010, 3011
# Pinned model/pack ids declared through customAssets so pack/scan discovery
# changes never shift template props (all above the 4000/5000/7000 scan ranges).
LANTERN, BOULDER, FERN, STOOL, CHEST, BARREL = 8110, 8111, 8112, 8113, 8114, 8115
PP_BANANAS, PP_CANDLEHOLDERS, PP_GOBLETS = 8100, 8101, 8102
PP_WAR_HAMMER, PP_PICKE, PP_BOWL = 8103, 8104, 8105
PP_FURNITURE, PP_FOOD_02, PP_FOOD_MEAT = 8106, 8107, 8108  # converted medieval_banquet_high.zip props

BASE_MODEL_ASSETS = [
    {'assetId': LANTERN, 'sourcePath': 'assets_src/models/Lantern_01/Lantern_01_4k.gltf',
     'metaPath': 'assets_src/models/Lantern_01/Lantern_01.meta.json', 'unitScale': 1.0},
    {'assetId': BOULDER, 'sourcePath': 'assets_src/models/boulder_01/boulder_01_4k.gltf',
     'metaPath': 'assets_src/models/boulder_01/boulder_01.meta.json', 'unitScale': 1.0},
    {'assetId': FERN, 'sourcePath': 'assets_src/models/fern_02/fern_02_4k.gltf',
     'metaPath': 'assets_src/models/fern_02/fern_02.meta.json', 'unitScale': 1.0},
    {'assetId': STOOL, 'sourcePath': 'assets_src/models/folding_wooden_stool/folding_wooden_stool_4k.gltf',
     'metaPath': 'assets_src/models/folding_wooden_stool/folding_wooden_stool.meta.json', 'unitScale': 1.0},
    {'assetId': CHEST, 'sourcePath': 'assets_src/models/treasure_chest/treasure_chest_4k.gltf',
     'metaPath': 'assets_src/models/treasure_chest/treasure_chest.meta.json', 'unitScale': 1.0},
    {'assetId': BARREL, 'sourcePath': 'assets_src/models/wine_barrel_01/wine_barrel_01_4k.gltf',
     'metaPath': 'assets_src/models/wine_barrel_01/wine_barrel_01.meta.json', 'unitScale': 1.0},
]
BANQUET_PACK_ASSETS = [
    {'assetId': PP_BANANAS, 'sourcePath': 'assets_src/packs/zz_bananas/bananas_4k.gltf',
     'metaPath': 'assets_src/packs/zz_bananas/zz_bananas.meta.json', 'unitScale': 1.0},
    {'assetId': PP_CANDLEHOLDERS, 'sourcePath': 'assets_src/packs/zz_brass_candleholders/brass_candleholders_4k.gltf',
     'metaPath': 'assets_src/packs/zz_brass_candleholders/zz_brass_candleholders.meta.json', 'unitScale': 1.0},
    {'assetId': PP_GOBLETS, 'sourcePath': 'assets_src/packs/zz_brass_goblets/brass_goblets_4k.gltf',
     'metaPath': 'assets_src/packs/zz_brass_goblets/zz_brass_goblets.meta.json', 'unitScale': 1.0},
    {'assetId': PP_BOWL, 'sourcePath': 'assets_src/packs/zz_wooden_bowl_01/wooden_bowl_01_4k.gltf',
     'metaPath': 'assets_src/packs/zz_wooden_bowl_01/zz_wooden_bowl_01.meta.json', 'unitScale': 1.0},
    {'assetId': PP_FURNITURE, 'sourcePath': 'assets_src/packs/zzz_banquet_ukqocheaw/banquet_ukqocheaw.glb',
     'metaPath': 'assets_src/packs/zzz_banquet_ukqocheaw/zzz_banquet_ukqocheaw.meta.json', 'unitScale': 1.0},
    {'assetId': PP_FOOD_02, 'sourcePath': 'assets_src/packs/zzz_banquet_wd5ffbnaa/banquet_wd5ffbnaa.glb',
     'metaPath': 'assets_src/packs/zzz_banquet_wd5ffbnaa/zzz_banquet_wd5ffbnaa.meta.json', 'unitScale': 1.0},
    {'assetId': PP_FOOD_MEAT, 'sourcePath': 'assets_src/packs/zzz_banquet_wjojcfp/banquet_wjojcfp.glb',
     'metaPath': 'assets_src/packs/zzz_banquet_wjojcfp/zzz_banquet_wjojcfp.meta.json', 'unitScale': 1.0},
]

# Local minY of each kit mesh (used to seat pieces on terrain for ruins).
KIT_MIN_Y = {
    FOUNDATION: -0.5, WALL: -1.5, WALL_DOOR: -1.5, WALL_WINDOW: -1.5, PILLAR: -1.5,
    WOOD_FLOOR: -0.125, BEAM: -0.175, STAIRS: -1.5, ROOF: -0.75, BATTLEMENT: -0.5,
    COBBLE: -0.05,
}
PROP_HALF_Y = {LANTERN: 0.15, BOULDER: 0.5, FERN: 0.21, STOOL: 0.22, CHEST: 0.31, BARREL: 0.44,
               PP_BANANAS: 0.09, PP_CANDLEHOLDERS: 0.418, PP_GOBLETS: 0.136,
               PP_WAR_HAMMER: 0.356, PP_PICKE: 0.558, PP_BOWL: 0.047,
               PP_FURNITURE: 0.08, PP_FOOD_02: 0.03, PP_FOOD_MEAT: 0.02}


def mat(x, y, z, yaw_deg=0.0, scale=1.0):
    a = math.radians(yaw_deg)
    c, s = math.cos(a), math.sin(a)
    return [c * scale, 0.0, -s * scale, 0.0,
            0.0, scale, 0.0, 0.0,
            s * scale, 0.0, c * scale, 0.0,
            x, y, z, 1.0]


def inst(asset_id, transform, anchored=True):
    return {
        'assetId': asset_id,
        'transform': [round(v, 6) for v in transform],
        'anchored': anchored,
        'materialOverrideId': -1,
        'physicsState': {'linearVelocity': [0, 0, 0], 'angularVelocity': [0, 0, 0],
                         'sleeping': True, 'awake': False},
    }


def write_manifest(name, preset, grid, chunk, voxel, seed, ops, instances, custom_assets=None):
    os.makedirs(OUT_DIR, exist_ok=True)
    doc = {
        'version': 2,
        'terrainSeed': seed,
        'chunkGridSize': grid,
        'chunkSize': chunk,
        'voxelSize': voxel,
        'terrainPreset': preset,
        'csgOps': ops,
        'instances': instances,
        'customAssets': list(custom_assets or []),
        'customTextures': [],
        'materialOverrides': [],
        'playerPose': {'present': False, 'position': [0.0, 6.0, 18.0], 'yaw': 0.0,
                       'pitch': -0.2, 'mode': 'fly'},
    }
    path = os.path.join(OUT_DIR, name)
    with open(path, 'w', encoding='utf-8') as f:
        json.dump(doc, f, indent=2)
    print('wrote', path, 'instances', len(instances))


def smoothstep(e0, e1, x):
    t = max(0.0, min(1.0, (x - e0) / (e1 - e0)))
    return t * t * (3.0 - 2.0 * t)


def _hash_lattice(ix, iz, seed):
    h = (ix * 374761393 + iz * 668265263 + seed * 2246822519) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    h ^= h >> 16
    return (h & 0xFFFFFF) / 16777215.0


def _value_noise2(x, z, seed):
    ix = math.floor(x)
    iz = math.floor(z)
    fx = x - ix
    fz = z - iz
    ux = fx * fx * (3.0 - 2.0 * fx)
    uz = fz * fz * (3.0 - 2.0 * fz)
    a = _hash_lattice(ix, iz, seed)
    b = _hash_lattice(ix + 1, iz, seed)
    c = _hash_lattice(ix, iz + 1, seed)
    d = _hash_lattice(ix + 1, iz + 1, seed)
    ab = a + (b - a) * ux
    cd = c + (d - c) * ux
    return ab + (cd - ab) * uz


def _ridged_fbm(x, z, seed, octaves):
    total = 0.0
    amp = 0.55
    freq = 1.0
    norm = 0.0
    for o in range(octaves):
        n = _value_noise2(x * freq, z * freq, seed + o * 17)
        n = 1.0 - abs(n * 2.0 - 1.0)
        total += n * n * amp
        norm += amp
        amp *= 0.5
        freq *= 2.03
    return total / norm if norm > 0.0 else 0.0


def terrain_height(preset, x, z, seed=1337):
    s = seed * 0.137
    pad = math.sqrt(x * x + z * z)
    if preset == 'flat':
        h = 0.05 * math.sin(x * 0.07 + s) * math.cos(z * 0.06 - s)
        return h * smoothstep(9.0, 15.5, pad)
    if preset == 'rolling':
        h = (2.4 * math.sin(x * 0.09 + s) * math.cos(z * 0.08 - s * 0.7) +
             1.3 * math.sin((x + z) * 0.13 + s * 0.3) +
             0.55 * math.sin(x * 0.27 - z * 0.21 + s))
        return h * smoothstep(9.0, 16.0, pad)
    if preset == 'cliffside':
        h = (1.9 * math.sin(x * 0.10 + s) * math.cos(z * 0.08 - s * 0.7) +
             0.9 * math.sin((x + z) * 0.14 + s * 0.3))
        cliff_crag = _ridged_fbm(x * 0.055 + 2.3, z * 0.055 - 1.1, seed + 101, 4)
        h += 12.0 * smoothstep(14.0, 26.0, x) * (0.82 + 0.18 * math.sin(z * 0.11 + s)) * (0.68 + 0.64 * cliff_crag)
        side_crag = _ridged_fbm(x * 0.07 + 3.1, z * 0.07 - 1.7, seed + 211, 3)
        h += 4.0 * smoothstep(18.0, 34.0, -z) * (0.8 + 0.2 * math.cos(x * 0.09 - s)) * (0.70 + 0.60 * side_crag)
        h += 0.55 * (_ridged_fbm(x * 0.09 + 7.3, z * 0.09 + 2.1, seed + 307, 3) - 0.30) * smoothstep(6.0, 14.0, pad)
        return h * smoothstep(9.0, 16.0, pad)
    h = (1.25 * math.sin(x * 0.11 + s) * math.cos(z * 0.09 - s * 0.7) +
         0.65 * math.sin((x + z) * 0.17 + s * 0.3) +
         0.30 * math.sin(x * 0.31 - z * 0.23 + s))
    ridge_crag = _ridged_fbm(x * 0.07 + 1.9, z * 0.07 - 4.2, seed + 401, 4)
    ridge = 8.5 * math.exp(-((x - 16.5) ** 2) / (2.0 * 6.5 * 6.5)) * (0.78 + 0.22 * math.sin(z * 0.13 + s)) * (0.72 + 0.56 * ridge_crag)
    h += ridge
    h += 0.45 * (_ridged_fbm(x * 0.085 - 2.7, z * 0.085 + 5.4, seed + 503, 3) - 0.32) * smoothstep(10.0, 16.0, pad)
    h *= smoothstep(9.0, 15.5, pad)
    cap_x = smoothstep(10.0, 4.4, abs(x - 18.0))
    cap_z = smoothstep(20.45, 19.95, abs(z))
    cap_w = cap_x * cap_z
    cap_h = 9.15 + 0.30 * math.sin(z * 0.09 + s)
    h = h * (1.0 - cap_w) + max(h, cap_h) * cap_w
    return h


def tunnel_op():
    return {'type': 'carveBox', 'center': [18.0, 6.2, 0.0], 'radius': 0.0,
            'bmin': [15.5, 4.8, -20.0], 'bmax': [20.5, 7.6, 20.0]}


def keep_shell():
    out = []
    kx0, kx1, kz0, kz1 = -6.0, -4.0, -3.0, -1.0

    def anchor(asset, x, y, z, yaw=0.0):
        out.append(inst(asset, mat(x, y, z, yaw)))

    for fx in (kx0, kx1):
        for fz in (kz0, kz1):
            anchor(FOUNDATION, fx, -0.5, fz)
    # Ground story walls on a 2 m perimeter around x[-7,-3], z[-4,0].
    anchor(WALL_WINDOW, kx0, 1.5, 0.0)
    anchor(WALL_DOOR, kx1, 1.5, 0.0)
    anchor(WALL_WINDOW, kx0, 1.5, -4.0)
    anchor(WALL, kx1, 1.5, -4.0)
    anchor(WALL_WINDOW, -7.0, 1.5, kz0, 90.0)
    anchor(WALL, -7.0, 1.5, kz1, 90.0)
    anchor(WALL, -3.0, 1.5, kz0, 90.0)
    anchor(WALL_WINDOW, -3.0, 1.5, kz1, 90.0)
    # Upper story.
    anchor(WALL_WINDOW, kx0, 4.5, 0.0)
    anchor(WALL_WINDOW, kx1, 4.5, 0.0)
    anchor(WALL, kx0, 4.5, -4.0)
    anchor(WALL_WINDOW, kx1, 4.5, -4.0)
    anchor(WALL, -7.0, 4.5, kz0, 90.0)
    anchor(WALL_WINDOW, -7.0, 4.5, kz1, 90.0)
    anchor(WALL_WINDOW, -3.0, 4.5, kz0, 90.0)
    anchor(WALL, -3.0, 4.5, kz1, 90.0)
    # Mezzanine, stairs, roof, terrace, crenellations.
    anchor(WOOD_FLOOR, kx1, 2.875, kz0)
    anchor(WOOD_FLOOR, kx1, 2.875, kz1)
    anchor(STAIRS, kx0, 1.5, -2.0)
    anchor(ROOF, kx0, 6.75, kz0)
    anchor(ROOF, kx1, 6.75, kz0)
    anchor(WOOD_FLOOR, kx0, 5.875, kz1)
    anchor(WOOD_FLOOR, kx1, 5.875, kz1)
    anchor(BATTLEMENT, kx0, 6.5, 0.0)
    anchor(BATTLEMENT, kx1, 6.5, 0.0)
    anchor(BATTLEMENT, -7.0, 6.5, kz1, 90.0)
    anchor(BATTLEMENT, -3.0, 6.5, kz1, 90.0)
    return out


def courtyard_slabs():
    out = []
    for sx in (-2.0, 0.0, 2.0, 4.0):
        for sz in (1.0, 3.0, 5.0, 7.0):
            out.append(inst(COBBLE, mat(sx, 0.05, sz)))
    return out


def prop(asset, x, ground_y, z, yaw=0.0, scale=1.0, sink=0.0, anchored=False):
    pos_y = ground_y + PROP_HALF_Y[asset] * scale - sink * scale
    return inst(asset, mat(x, pos_y, z, yaw, scale), anchored=anchored)


def template_keep_courtyard():
    items = keep_shell() + courtyard_slabs()
    court = 0.12
    # Barrels, chests, stools (courtyard + keep interior).
    items.append(prop(BARREL, -1.30, court, 1.90, 15.0))
    items.append(prop(BARREL, 2.95, court, 5.30, 40.0))
    items.append(prop(BARREL, -4.55, 0.0, -2.45, 70.0))
    items.append(prop(CHEST, 1.35, court, 6.15, -25.0))
    items.append(prop(CHEST, -0.55, court, 6.65, 12.0))
    items.append(prop(CHEST, -3.55, 0.0, -3.35, 0.0))
    items.append(prop(STOOL, -3.65, 0.0, -1.55, 30.0))
    items.append(prop(STOOL, 3.55, court, 3.20, -50.0))
    items.append(prop(LANTERN, -5.15, 0.0, 0.52, 20.0, 1.6, 0.0, True))
    items.append(prop(LANTERN, -2.85, 0.0, 0.52, -15.0, 1.6, 0.0, True))
    # Boulders framing the ridge cave mouth.
    for (x, z, yaw, sc, sink) in ((14.10, 21.05, 20.0, 1.55, 0.10),
                                  (21.90, 21.35, 130.0, 1.80, 0.12),
                                  (16.20, 22.55, 75.0, 1.15, 0.08),
                                  (20.35, 22.85, 210.0, 1.30, 0.10)):
        items.append(prop(BOULDER, x, terrain_height('valley_ridge', x, z), z, yaw, sc, sink, True))
    for (x, z, yaw, sc) in ((-7.65, 0.85, 20.0, 1.35), (-2.35, -4.65, 140.0, 1.25),
                            (12.60, 19.55, 55.0, 1.45), (22.85, 17.45, 200.0, 1.55),
                            (18.35, 23.65, 280.0, 1.30)):
        items.append(prop(FERN, x, terrain_height('valley_ridge', x, z), z, yaw, sc, 0.02, True))
    write_manifest('keep_courtyard.scene.json', 'valley_ridge', [6, 3, 6], 32, 0.5, 1337,
                   [tunnel_op()], items, BASE_MODEL_ASSETS)


def template_empty_flat():
    write_manifest('empty_flat.scene.json', 'flat', [6, 3, 6], 32, 0.5, 1337, [], [])


def template_banquet_table():
    # Small banquet table preview (not the Great Hall content): keep shell on a
    # clean flat pad with a table from the wood floor kit, seating, wall
    # barrels/chests, lanterns, brass candelabra and Poly Haven food/brassware.
    items = keep_shell()
    for sx in (-6.0, -4.0):
        for sz in (-3.0, -1.0):
            items.append(inst(COBBLE, mat(sx, 0.05, sz)))
    TABLE_Y = 0.775  # wood_floor half thickness 0.125 -> tabletop at 0.90
    TOP = 0.90
    items.append(inst(WOOD_FLOOR, mat(-4.55, TABLE_Y, -1.95)))
    # Seating around the table.
    for (x, z, yaw) in ((-4.55, -0.55, 0.0), (-4.55, -3.35, 180.0),
                        (-3.35, -2.55, -90.0), (-5.45, -0.55, 20.0)):
        items.append(prop(STOOL, x, 0.0, z, yaw))
    # Wall barrels and chests.
    for (x, z, yaw) in ((-6.45, -0.55, 20.0), (-3.55, -0.55, -30.0)):
        items.append(prop(BARREL, x, 0.0, z, yaw))
    for (x, z, yaw) in ((-6.35, -3.45, 0.0), (-3.55, -3.45, 0.0)):
        items.append(prop(CHEST, x, 0.0, z, yaw))
    # Warm interior lanterns (Slice 5 point lights auto-attach).
    for (x, z, yaw) in ((-6.45, -0.55, 15.0), (-3.55, -1.35, -20.0),
                        (-6.15, -3.40, 5.0), (-4.15, -0.55, 40.0)):
        items.append(prop(LANTERN, x, 0.0, z, yaw, 1.4, 0.0, True))
    # Table spread: brass candelabra also receive warm point lights.
    items.append(prop(PP_CANDLEHOLDERS, -5.20, TOP, -2.55, 15.0))
    items.append(prop(PP_CANDLEHOLDERS, -3.95, TOP, -2.45, -25.0))
    items.append(prop(PP_GOBLETS, -5.05, TOP, -1.85, 20.0))
    items.append(prop(PP_GOBLETS, -4.55, TOP, -1.65, -30.0))
    items.append(prop(PP_GOBLETS, -4.10, TOP, -2.00, 70.0))
    items.append(prop(PP_BOWL, -4.85, TOP, -1.35, 10.0))
    items.append(prop(PP_BANANAS, -4.20, TOP, -1.40, -15.0))
    items.append(prop(PP_FURNITURE, -4.55, TOP, -1.95, 0.0))
    items.append(prop(PP_FOOD_02, -5.35, TOP, -1.45, 25.0))
    items.append(prop(PP_FOOD_02, -3.80, TOP, -2.55, -10.0))
    items.append(prop(PP_FOOD_MEAT, -4.70, TOP, -2.35, 5.0))
    items.append(prop(PP_FOOD_MEAT, -4.25, TOP, -2.55, 35.0))
    write_manifest('banquet_table.scene.json', 'flat', [6, 3, 6], 32, 0.5, 1337, [], items,
                   BASE_MODEL_ASSETS + BANQUET_PACK_ASSETS)


def template_village_ruins():
    preset = 'rolling'
    items = []
    # Courtyard pad remains clear near origin; scatter ruins around it.
    ruins = [
        # asset, x, z, yaw, scale, extra lift
        (WALL, -12.0, 4.0, 12.0, 1.0, 0.0),
        (WALL_WINDOW, -14.05, 3.75, 18.0, 1.0, 0.0),
        (WALL, -13.0, 6.0, 104.0, 1.0, 0.0),
        (WALL_DOOR, -10.0, 8.0, -8.0, 1.0, 0.0),
        (PILLAR, -15.8, 7.2, 0.0, 1.0, 0.0),
        (PILLAR, -16.6, 10.1, 0.0, 1.0, 0.0),
        (BATTLEMENT, -12.0, 7.4, 86.0, 1.0, 0.0),
        (ROOF, -18.5, 2.5, 32.0, 1.0, 0.0),
        (ROOF, -18.5, -1.0, 212.0, 1.0, 0.0),
        (BEAM, -15.8, 7.2, 45.0, 1.0, 2.4),
        (BEAM, -11.4, 6.2, 20.0, 1.0, 2.4),
        (BEAM, -14.2, 9.6, -35.0, 1.0, 0.0),
        (WALL_WINDOW, 12.5, -9.5, -22.0, 1.0, 0.0),
        (WALL, 14.6, -9.0, -15.0, 1.0, 0.0),
        (WALL, 11.2, -11.6, 70.0, 1.0, 0.0),
        (PILLAR, 17.2, -9.6, 0.0, 1.0, 0.0),
        (BATTLEMENT, 13.6, -12.4, -20.0, 1.0, 0.0),
        (ROOF, 16.0, -12.8, 42.0, 1.0, 0.0),
        (WOOD_FLOOR, 13.5, -9.2, 0.0, 1.0, 2.9),
        (FOUNDATION, 9.5, -13.5, 0.0, 1.0, 0.0),
        (WALL, 9.5, -13.5, 30.0, 1.0, 1.0),
    ]
    for (asset, x, z, yaw, sc, lift) in ruins:
        gy = terrain_height(preset, x, z)
        miny = KIT_MIN_Y[asset]
        cy = gy + (-miny) * sc + lift
        items.append(inst(asset, mat(x, cy, z, yaw, sc)))
    # Props and flora in the ruined village.
    for (x, z, yaw, sc, asset) in ((-10.4, 4.6, 20.0, 1.0, BARREL), (-11.8, 8.8, 65.0, 1.0, BARREL),
                                   (-9.4, 7.4, -15.0, 1.0, CHEST), (12.8, -8.0, 25.0, 1.0, CHEST),
                                   (11.4, -10.9, 10.0, 1.0, STOOL), (-16.0, 8.6, -30.0, 1.0, STOOL)):
        items.append(prop(asset, x, terrain_height(preset, x, z), z, yaw, sc, 0.01, True))
    for (x, z, yaw, sc) in ((-8.2, 3.2, 20.0, 1.3), (-17.0, 5.4, 120.0, 1.5), (-13.8, 9.3, 210.0, 1.2),
                            (8.2, -8.6, 40.0, 1.4), (15.0, -10.2, 170.0, 1.35), (10.6, -12.4, 250.0, 1.25)):
        items.append(prop(FERN, x, terrain_height(preset, x, z), z, yaw, sc, 0.02, True))
    for (x, z, yaw, sc, sink) in ((-18.6, 8.8, 30.0, 1.6, 0.12), (-9.0, 11.0, 150.0, 1.3, 0.1),
                                  (18.4, -7.2, 80.0, 1.7, 0.12), (9.6, -15.4, 220.0, 1.25, 0.1)):
        items.append(prop(BOULDER, x, terrain_height(preset, x, z), z, yaw, sc, sink, True))
    write_manifest('village_ruins.scene.json', preset, [6, 3, 6], 32, 0.5, 1337, [], items,
                   BASE_MODEL_ASSETS)


def main():
    template_empty_flat()
    template_keep_courtyard()
    template_banquet_table()
    template_village_ruins()


if __name__ == '__main__':
    main()
