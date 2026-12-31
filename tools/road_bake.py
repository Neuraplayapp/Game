"""Shared baked-road builder for the scene generators.

Mirrors the castle-town reference road (tools/gen_castle_town.py): a smooth
Catmull-Rom road path, the same zzzz_floor_cobble tiles (4 m slab scaled 0.62 =
2.48 m), laid every 1.42 m so neighbouring tiles overlap by more than a metre
(the road never opens a gap at a joint), each tile fitted to the terrain height,
pitch and cross-slope roll, plus a clearance lift so the terrain never pokes
through the tile surface, and paintLayer dabs for the mud road body and the
soft shoulder beside it.

Tile axes follow the castle road convention: yaw puts the tile's local +Z along
the travel direction (the engine keeps along-path joints flush and sinks only
the width-side rims, which are local +-X).

Road tiles are the zzzz_floor_cobble pack (assetId 8402, model name contains
floor_cobble) so the engine road detection flags them with the road material
bit, the edge blend and the road TLAS mask.
"""
import math

ROAD_ASSET_ID = 8402
ROAD_ASSET_SRC = "assets_src/packs/zzzz_floor_cobble/floor_cobble.glb"
ROAD_ASSET_META = "assets_src/packs/zzzz_floor_cobble/zzzz_floor_cobble.meta.json"
TILE_LEN = 2.48
TILE_SCALE = 0.62
TILE_SY = 1.2
TILE_TOP = 0.05 * TILE_SY   # tile top sits 0.06 m above the instance origin
ROAD_STEP = 1.42
MUD_LAYER = 3
GRASS_LAYER = 0


def road_smooth(ctrl, step=0.4):
    """Catmull-Rom resample of the control points (same as the castle road)."""
    pts = []
    for i in range(len(ctrl) - 1):
        p0 = ctrl[max(i - 1, 0)]
        p1 = ctrl[i]
        p2 = ctrl[i + 1]
        p3 = ctrl[min(i + 2, len(ctrl) - 1)]
        seg = math.hypot(p2[0] - p1[0], p2[1] - p1[1])
        n = max(2, int(seg / step))
        for k in range(n):
            t = k / n
            t2, t3 = t * t, t * t * t
            x = 0.5 * ((2 * p1[0]) + (-p0[0] + p2[0]) * t
                       + (2 * p0[0] - 5 * p1[0] + 4 * p2[0] - p3[0]) * t2
                       + (-p0[0] + 3 * p1[0] - 3 * p2[0] + p3[0]) * t3)
            z = 0.5 * ((2 * p1[1]) + (-p0[1] + p2[1]) * t
                       + (2 * p0[1] - 5 * p1[1] + 4 * p2[1] - p3[1]) * t2
                       + (-p0[1] + 3 * p1[1] - 3 * p2[1] + p3[1]) * t3)
            pts.append((x, z))
    pts.append(ctrl[-1])
    return pts


class RoadPath:
    def __init__(self, ctrl, step=0.4):
        self.pts = road_smooth(ctrl, step)
        self.len = [0.0]
        for i in range(1, len(self.pts)):
            self.len.append(self.len[-1] + math.hypot(self.pts[i][0] - self.pts[i - 1][0],
                                                      self.pts[i][1] - self.pts[i - 1][1]))
        self.total = self.len[-1]

    def at(self, s):
        if s <= 0.0:
            return self.pts[0], self._tangent(0)
        for i in range(1, len(self.pts)):
            if self.len[i] >= s:
                f = (s - self.len[i - 1]) / max(self.len[i] - self.len[i - 1], 1e-6)
                px = self.pts[i - 1][0] + (self.pts[i][0] - self.pts[i - 1][0]) * f
                pz = self.pts[i - 1][1] + (self.pts[i][1] - self.pts[i - 1][1]) * f
                dx = self.pts[i][0] - self.pts[i - 1][0]
                dz = self.pts[i][1] - self.pts[i - 1][1]
                ln = math.hypot(dx, dz) or 1.0
                return (px, pz), (dx / ln, dz / ln)
        return self.pts[-1], self._tangent(len(self.pts) - 2)

    def _tangent(self, i):
        dx = self.pts[i + 1][0] - self.pts[i][0]
        dz = self.pts[i + 1][1] - self.pts[i][1]
        ln = math.hypot(dx, dz) or 1.0
        return (dx / ln, dz / ln)


def ramp_profile(path, height, start_h, end_h, spacing=1.05, max_slope=0.60):
    """Smoothed walkable height profile along a road path (castle road ramp)."""
    n = max(2, int(path.total / spacing) + 1)
    samples = []
    hs = []
    for k in range(n):
        s = min(path.total - 0.01, k * (path.total / (n - 1)))
        (px, pz), _ = path.at(s)
        samples.append((s, px, pz))
        hs.append(height(px, pz))
    hs[0] = start_h
    hs[-1] = end_h
    ds = path.total / max(n - 1, 1)
    for _ in range(18):
        nh = hs[:]
        for i in range(1, n - 1):
            nh[i] = (hs[i - 1] + 2.0 * hs[i] + hs[i + 1]) * 0.25
        nh[0] = start_h
        nh[-1] = end_h
        hs = nh
    for _ in range(4):
        for i in range(1, n):
            hs[i] = max(hs[i - 1] - max_slope * ds, min(hs[i - 1] + max_slope * ds, hs[i]))
        hs[-1] = end_h
        for i in range(n - 2, -1, -1):
            hs[i] = max(hs[i + 1] - max_slope * ds, min(hs[i + 1] + max_slope * ds, hs[i]))
        hs[0] = start_h
    return samples, hs


def _plane_y(cy, roll_deg, pitch_deg, u, v):
    """World height of the tile top plane at local (u = width, v = travel)."""
    r = math.radians(roll_deg)
    p = math.radians(pitch_deg)
    return cy + TILE_TOP + u * math.sin(r) * math.cos(p) - v * math.sin(p)


def _tile_to_world(px, pz, yaw_deg, lu, lv):
    y = math.radians(yaw_deg)
    return (px + lu * math.cos(y) + lv * math.sin(y),
            pz - lu * math.sin(y) + lv * math.cos(y))


def _world_to_tile(px, pz, yaw_deg, wx, wz):
    y = math.radians(yaw_deg)
    dx = wx - px
    dz = wz - pz
    return (dx * math.cos(y) - dz * math.sin(y),
            dx * math.sin(y) + dz * math.cos(y))


def lay_road(path, height, add_tile, start_pad=0.5, end_pad=0.5, step=ROAD_STEP,
             tile_len=TILE_LEN, sc=TILE_SCALE, lift_margin=0.008, max_lift=0.30):
    """Lay overlapping cobble tiles along a road path, fitted to the terrain.

    add_tile(x, y, z, ry, rx, rz, sx, sy, sz) is called once per tile.
    Returns the tile list (dicts) used by continuity_check().
    """
    span = max(path.total - start_pad - end_pad, 0.1)
    ntiles = max(1, int(span / step) + 1)
    halfw = 4.0 * sc * 0.5
    half = tile_len * 0.5
    tiles = []
    for k in range(ntiles):
        s = min(path.total - end_pad, start_pad + k * (span / max(ntiles - 1, 1)))
        (px, pz), (tx, tz) = path.at(s)
        yaw = math.degrees(math.atan2(tx, tz))
        hf = height(px - tx * half, pz - tz * half)
        hb = height(px + tx * half, pz + tz * half)
        sx_, sz_ = tz, -tx
        hp = height(px + sx_ * halfw, pz + sz_ * halfw)
        hn = height(px - sx_ * halfw, pz - sz_ * halfw)
        slope = max(-0.82, min(0.82, (hb - hf) / tile_len))
        pitch = -math.degrees(math.asin(slope))
        roll = math.degrees(math.atan2(hp - hn, 2.0 * halfw))
        cy = 0.5 * (hf + hb) - 0.005
        # Clearance lift: the flat top region (|u| <= 0.5 * half = one engine
        # rim-sink onset) and the along-path ends must sit above the terrain at
        # every sampled point so no soil pokes through the road surface.
        lift = 0.0
        if lift_margin >= 0.0:
            for iu in (-0.5 * half, 0.0, 0.5 * half):
                for iv in (-half, -0.5 * half, 0.0, 0.5 * half, half):
                    wx, wz = _tile_to_world(px, pz, yaw, iu, iv)
                    py = _plane_y(cy, roll, pitch, iu, iv)
                    lift = max(lift, height(wx, wz) - py)
            lift = min(max_lift, max(0.0, lift + lift_margin)) if lift > 0.0 else 0.0
            cy += lift
        add_tile(px, cy, pz, yaw, pitch, roll, sc, TILE_SY, sc)
        tiles.append({"x": px, "y": cy, "z": pz, "yaw": yaw, "pitch": pitch, "roll": roll,
                      "half": half, "scale": sc, "lift": lift, "s": s})
    return tiles


def paint_dab(ops, x, z, y, radius, layer, strength):
    ops.append({"type": "paintLayer", "center": [x, y, z], "radius": float(radius),
                "bmin": [0.0, 0.0, 0.0], "bmax": [0.0, 0.0, 0.0],
                "layer": int(layer), "strength": float(strength)})


def paint_along_path(path, ops, height, radius, layer, strength, spacing=2.1,
                     jitter=0.7, rng=None, start=0.0, end=0.0):
    """Mud road body / shoulder dabs along a road path (castle road paint)."""
    span = path.total - start - end
    n = max(2, int(span / spacing) + 1)
    for k in range(n):
        s = start + span * k / max(n - 1, 1)
        (px, pz), (tx, tz) = path.at(s)
        ox, oz = -tz, tx
        j = jitter * ((rng.random() * 2.0 - 1.0) if rng is not None else 0.0)
        wx, wz = px + ox * j, pz + oz * j
        r = radius * (rng.uniform(0.85, 1.15) if rng is not None else 1.0)
        paint_dab(ops, wx, wz, height(wx, wz), r, layer, strength)


def road_paint(path, ops, height, rng, width=TILE_LEN, start=0.15, end=0.15):
    """Castle-style paint: mud body under the tiles plus soft grass shoulders."""
    paint_along_path(path, ops, height, width * 0.5 + 0.6, MUD_LAYER, 2.2,
                     spacing=1.9, jitter=0.5, rng=rng, start=start, end=end)
    paint_along_path(path, ops, height, width * 0.5 - 0.25, GRASS_LAYER, 1.5,
                     spacing=2.6, jitter=width * 0.35 + 0.6, rng=rng, start=start + 0.3,
                     end=end + 0.3)


def continuity_check(name, path, tiles, height, half_width_lateral=0.55):
    """Assert the road is a continuous road without gaps.

    Samples the path every 0.2 m and three lateral offsets (centre and both
    sides of the visible strip). A sample fails when no tile covers it (gap)
    or when the tile surface sits below the terrain there (terrain poke).
    """
    step = 0.2
    samples = max(2, int(path.total / step) + 1)
    uncovered = 0
    pokes = 0
    min_clear = 1e9
    worst_gap = 0.0
    gap_run = 0.0
    for i in range(samples):
        s = path.total * i / (samples - 1)
        (px, pz), (tx, tz) = path.at(s)
        ok_here = True
        for lat in (-half_width_lateral, 0.0, half_width_lateral):
            wx, wz = px - tz * lat, pz + tx * lat
            covered = False
            best_clear = -1e9
            for t in tiles:
                u, v = _world_to_tile(t["x"], t["z"], t["yaw"], wx, wz)
                if abs(u) <= t["half"] and abs(v) <= t["half"]:
                    covered = True
                    py = _plane_y(t["y"], t["roll"], t["pitch"], u, v)
                    best_clear = max(best_clear, py - height(wx, wz))
            if not covered:
                uncovered += 1
                ok_here = False
            else:
                min_clear = min(min_clear, best_clear)
                if best_clear < -0.002:
                    pokes += 1
                    ok_here = False
        if ok_here:
            gap_run = 0.0
        else:
            gap_run += step
            worst_gap = max(worst_gap, gap_run)
    ok = uncovered == 0 and pokes == 0
    lifts = [t.get("lift", 0.0) for t in tiles]
    print("[road] %s tiles=%d length=%.1f m minClear=%.3f m liftMax=%.3f m gaps=%d pokes=%d worstRun=%.2f m -> %s"
          % (name, len(tiles), path.total, min_clear if min_clear < 1e8 else 0.0,
             max(lifts) if lifts else 0.0, uncovered, pokes, worst_gap,
             "PASS" if ok else "FAIL"))
    return ok, {"uncovered": uncovered, "pokes": pokes, "min_clear": min_clear,
                "worst_gap": worst_gap}
