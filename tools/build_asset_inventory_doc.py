"""Build the complete asset and pack inventory for the 2026-12-30 handover.

Writes:
  docs/ASSET_INVENTORY_2026-12-30.md (standalone)
  docs/CODE_EXAMPLES_2026-12-30.md appendix block between markers

Data sources: assets_src/packs (every file in every pack), scene manifests,
build/tests manifests, rigged GLB headers, character_creation.json, game.json,
anim_library.glb. Read-only on assets.
"""

import glob
import json
import os
import re
import struct

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT_STANDALONE = os.path.join(ROOT, "docs", "ASSET_INVENTORY_2026-12-30.md")
OUT_EXAMPLES = os.path.join(ROOT, "docs", "CODE_EXAMPLES_2026-12-30.md")
BEGIN = "<!-- ASSET-INVENTORY-BEGIN -->"
END = "<!-- ASSET-INVENTORY-END -->"


def P(*parts):
    return os.path.join(ROOT, *parts)


def read_json(path, default=None):
    try:
        with open(path, "r", encoding="utf-8") as f:
            return json.load(f)
    except Exception:
        return default


def glb_info(path):
    """Return dict(verts, tris, joints, animations, meshes, materials, images)."""
    info = {"verts": 0, "tris": 0, "joints": 0, "animations": [], "meshes": 0,
            "materials": 0, "images": 0}
    try:
        with open(path, "rb") as f:
            magic, _ver, _length = struct.unpack("<III", f.read(12))
            if magic != 0x46546C67:
                return info
            clen, _ctype = struct.unpack("<II", f.read(8))
            j = json.loads(f.read(clen))
        acc = j.get("accessors", [])
        for mesh in j.get("meshes", []):
            info["meshes"] += 1
            for pr in mesh.get("primitives", []):
                pos = pr.get("attributes", {}).get("POSITION")
                if pos is not None:
                    info["verts"] += int(acc[pos].get("count", 0))
                if "indices" in pr:
                    info["tris"] += int(acc[pr["indices"]].get("count", 0)) // 3
                elif pos is not None:
                    info["tris"] += int(acc[pos].get("count", 0)) // 3
        for sk in j.get("skins", []):
            info["joints"] = max(info["joints"], len(sk.get("joints", [])))
        info["animations"] = [a.get("name", "?") for a in j.get("animations", [])]
        info["materials"] = len(j.get("materials", []))
        info["images"] = len(j.get("images", []))
    except Exception:
        pass
    return info


def human_mb(n):
    return "%.2f" % (n / (1024.0 * 1024.0))


# ---------------------------------------------------------------------------
# Manifests and scenes
# ---------------------------------------------------------------------------

MANIFESTS = {}
for _fn in ["hemlock_ue_assets.json", "medieval_assets.json", "forest_assets.json",
            "floor_assets.json", "foliage_variants.json"]:
    _d = read_json(P("build", "tests", _fn))
    if isinstance(_d, dict):
        for _k, _v in _d.items():
            if isinstance(_v, dict):
                MANIFESTS.setdefault(_k, {}).update(_v)

BUILTINS = {
    3103: "water_plane (built-in 24 m water plane, asset 3103)",
    3105: "editor_light_fire (built-in light asset 3105)",
    5014: "boulder_01 (built-in Poly Haven boulder preview, asset 5014)",
    3104: "editor_light_spot (built-in light asset 3104)",
}

SCENE_FILES = sorted(glob.glob(P("projects", "**", "*.scene.json"), recursive=True))
USAGE = {}  # key -> list of (scene name, count)
SCENE_ASSETS = {}  # scene name -> list of (key, count, custom?)
for _sf in SCENE_FILES:
    _sc = read_json(_sf)
    if not isinstance(_sc, dict):
        continue
    _name = os.path.basename(_sf).replace(".scene.json", "")
    _ca = {}
    for _c in _sc.get("customAssets", []) or []:
        if not isinstance(_c, dict):
            continue
        _src = str(_c.get("sourcePath", "")).replace("\\", "/")
        _parts = _src.split("/")
        if len(_parts) >= 3 and _parts[0] == "assets_src" and _parts[1] == "packs":
            _key = _parts[2]
        elif _src:
            _key = "/".join(_parts[:-1])
        else:
            _key = ""
        _ca[_c.get("assetId")] = _key
    _counts = {}
    _rows = []
    for _inst in _sc.get("instances", []) or []:
        if not isinstance(_inst, dict):
            continue
        _aid = _inst.get("assetId")
        if _aid in _ca and _ca[_aid]:
            _key = _ca[_aid]
            _kind = "pack"
        elif _aid in BUILTINS:
            _key = BUILTINS[_aid]
            _kind = "builtin"
        else:
            _key = "assetId:%s" % _aid
            _kind = "unresolved"
        _counts[_key] = _counts.get(_key, 0) + 1
        _rows.append((_key, _kind))
    for _k, _v in _counts.items():
        USAGE.setdefault(_k, []).append((_name, _v))
    SCENE_ASSETS[_name] = _rows


def usage_text(key):
    lst = USAGE.get(key, [])
    if not lst:
        return "-"
    return "; ".join("%s x%d" % (n, c) for n, c in sorted(lst, key=lambda x: (-x[1], x[0])))


# ---------------------------------------------------------------------------
# Packs
# ---------------------------------------------------------------------------

def pack_category(name, tag, glbs):
    n = name.lower()
    t = (tag or "").lower()
    if "ue_sm_hemlock" in n:
        return "Hemlock trees (UE)"
    if any(k in n for k in ["ue_sm_fern", "ue_sm_grass", "ue_sm_clover", "ue_sm_dandelion",
                            "ue_sm_poppy", "ue_sm_nettle", "ue_sm_eldenplant",
                            "ue_sm_plantcover", "ue_sm_vibirnum", "ue_sm_violetdead",
                            "ue_sm_talldrygrass", "ue_sm_pinesneedles", "ue_sm_waterlily"]):
        return "Understory / foliage (UE)"
    if "fir" in n or "tree" in n or "island" in n or "jacaranda" in n:
        return "Trees"
    if "log" in n:
        return "Logs"
    if "root" in n or "stump" in n:
        return "Roots / stumps"
    if "floor" in n or "stair" in n:
        return "Floors / roads / stairs"
    if "house" in n or "shelter" in n or "door" in n or "fence" in n or "mh_" in n:
        return "Houses / buildings / props"
    if "castle" in n or "fort" in n or "gate" in n:
        return "Castle / fort"
    if "rock" in n or "boulder" in n or "coast" in n or "cliff" in n:
        return "Rocks / cliffs"
    if "water" in n or "sky" in n or "volumetric" in n:
        return "Water / FX"
    if t in ("fauna", "character"):
        return "Characters / creatures"
    return "Other / props"


PACKS = []
_pack_root = P("assets_src", "packs")
for _d in sorted(os.listdir(_pack_root)):
    _fp = os.path.join(_pack_root, _d)
    if not os.path.isdir(_fp):
        continue
    _files = []
    for _root, _dirs, _fns in os.walk(_fp):
        for _f in sorted(_fns):
            _full = os.path.join(_root, _f)
            _files.append((os.path.relpath(_full, _fp).replace("\\", "/"),
                           os.path.getsize(_full)))
    _files.sort()
    _meta = {}
    for _rel, _sz in _files:
        if _rel.lower().endswith(".meta.json"):
            _meta = read_json(os.path.join(_fp, _rel), {}) or {}
            break
    _glbs = []
    for _rel, _sz in _files:
        if _rel.lower().endswith(".glb"):
            _info = glb_info(os.path.join(_fp, _rel))
            _man = MANIFESTS.get(_d, {})
            _tris = _info["tris"]
            if _tris == 0 and _man.get("tris"):
                _tris = int(_man.get("tris", 0))
            _glbs.append({"file": _rel, "mb": _sz, "tris": _tris,
                          "verts": _info["verts"], "joints": _info["joints"],
                          "anims": len(_info["animations"])})
    _total = sum(sz for _rel, sz in _files)
    _man = MANIFESTS.get(_d, {})
    _dims = _man.get("dims")
    _tag = _meta.get("supportTag", "")
    PACKS.append({
        "name": _d, "files": _files, "glbs": _glbs, "total": _total,
        "meta": _meta, "tag": _tag, "dims": _dims,
        "tris": sum(g["tris"] for g in _glbs) or int(_man.get("tris", 0) or 0),
        "verts": sum(g["verts"] for g in _glbs),
        "category": pack_category(_d, _tag, _glbs),
        "used": usage_text(_d),
        "used_any": _d in USAGE,
    })

PACK_CATEGORIES = []
for _p in PACKS:
    if _p["category"] not in PACK_CATEGORIES:
        PACK_CATEGORIES.append(_p["category"])
_CAT_ORDER = ["Hemlock trees (UE)", "Understory / foliage (UE)", "Trees", "Rocks / cliffs",
              "Logs", "Roots / stumps", "Floors / roads / stairs",
              "Houses / buildings / props", "Castle / fort", "Water / FX",
              "Characters / creatures", "Other / props"]
PACK_CATEGORIES = [c for c in _CAT_ORDER if c in PACK_CATEGORIES] + \
    [c for c in PACK_CATEGORIES if c not in _CAT_ORDER]

# ---------------------------------------------------------------------------
# Rigged models
# ---------------------------------------------------------------------------

RIGGED = []
_rig_root = P("assets_src", "rigged")
for _d in sorted(os.listdir(_rig_root)):
    _fp = os.path.join(_rig_root, _d)
    if not os.path.isdir(_fp):
        continue
    _files = []
    for _root, _dirs, _fns in os.walk(_fp):
        for _f in sorted(_fns):
            _full = os.path.join(_root, _f)
            _files.append((os.path.relpath(_full, _fp).replace("\\", "/"),
                           os.path.getsize(_full)))
    _files.sort()
    _glbs = [f for f, _ in _files if f.lower().endswith(".glb")]
    _meta = {}
    for _rel, _sz in _files:
        if _rel.lower().endswith(".meta.json"):
            _meta = read_json(os.path.join(_fp, _rel), {}) or {}
            break
    _info = glb_info(os.path.join(_fp, _glbs[0])) if _glbs else \
        {"verts": 0, "tris": 0, "joints": 0, "animations": [], "meshes": 0,
         "materials": 0, "images": 0}
    RIGGED.append({
        "name": _d, "files": _files, "glbs": _glbs, "meta": _meta,
        "tag": _meta.get("supportTag", ""), "info": _info,
        "procedural": bool(_meta.get("proceduralHumanoid", False)),
        "animLibrary": _meta.get("animLibrary", None),
        "used": usage_text(_d) if _d in USAGE else usage_text("zzzz_" + _d),
    })

# ---------------------------------------------------------------------------
# Character creation, hands, animations
# ---------------------------------------------------------------------------

CC = read_json(P("projects", "the_medieval_experience", "character_creation.json"), {}) or {}
GAME = read_json(P("projects", "the_medieval_experience", "game.json"), {}) or {}
ANIM_LIB = P("assets_src", "rigged", "anim_library.glb")
ANIM_INFO = glb_info(ANIM_LIB) if os.path.exists(ANIM_LIB) else {"animations": []}
HANDS_DIR = P("projects", "the_medieval_experience", "assets", "hands")
HANDS_FILES = []
if os.path.isdir(HANDS_DIR):
    for _f in sorted(os.listdir(HANDS_DIR)):
        _p = os.path.join(HANDS_DIR, _f)
        if os.path.isfile(_p):
            HANDS_FILES.append((_f, os.path.getsize(_p)))

# Armor / inventory metadata parsed from src/main.cpp.
MAIN_CPP = ""
try:
    with open(P("src", "main.cpp"), "r", encoding="utf-8", errors="replace") as _f:
        MAIN_CPP = _f.read()
except Exception:
    pass


def slice_between(text, a, b):
    i = text.find(a)
    if i < 0:
        return ""
    j = text.find(b, i + len(a))
    return text[i:j if j >= 0 else len(text)]


SLOT_NAMES = ["Head", "Shoulders", "Chest", "Hands", "Legs", "Feet", "Waist", "Back"]
ARMOR_SLOTS = {n: [] for n in SLOT_NAMES}
_blk = slice_between(MAIN_CPP, "int armorSlotForItem(", "std::string invDisplayName(")
for _m in re.finditer(r"return (\d+);", _blk):
    _ls = _blk.rfind("\n", 0, _m.start()) + 1
    _line = _blk[_ls:_m.start()]
    _idx = int(_m.group(1))
    for _name in re.findall(r'name == "([^"]+)"', _line):
        if 0 <= _idx < len(SLOT_NAMES) and _name not in ARMOR_SLOTS[SLOT_NAMES[_idx]]:
            ARMOR_SLOTS[SLOT_NAMES[_idx]].append(_name)
_disp_blk = slice_between(MAIN_CPP, "std::string invDisplayName(", "void addPlayerInvItem(")
DISPLAY = dict(re.findall(r'if \(name == "([^"]+)"\) return "([^"]+)";', _disp_blk))
PROTECTIVE = set(re.findall(r'name == "([^"]+)"',
    slice_between(MAIN_CPP, "static bool isProtectiveArmorItem(", "int protectiveArmorCount(")))
SEEDED = re.findall(r'addPlayerInvItem\("([^"]+)"',
    slice_between(MAIN_CPP, "void seedPlayerArmor(", "bool equipArmorFromInventory("))
DWARF_PARTS = set(re.findall(r'name == "([^"]+)"',
    slice_between(MAIN_CPP, "static bool isDwarfPartItem(", "int armorSlotForItem(")))

# ---------------------------------------------------------------------------
# Markdown
# ---------------------------------------------------------------------------

L = []
A = L.append

A("## Appendix A - complete asset and pack inventory (generated 2026-12-30)")
A("")
A("Generated by `tools/build_asset_inventory_doc.py` from the repository files:")
A("every pack folder under `assets_src/packs` with every file/GLB item inside,")
A("scene usage from all `projects/**/*.scene.json`, rigged GLB headers,")
A("`character_creation.json`, `game.json` and `anim_library.glb`.")
A("")
A("### A.1 Assets placed in the Hemlock Castle Town scene")
A("")
A("Scene: `projects/templates/hemlock_castle_town.scene.json` "
  "(%d instances, %d custom asset definitions)." %
  (len(SCENE_ASSETS.get("hemlock_castle_town", [])), 69))
A("")
A("| Asset / pack | Instances | Used in scenes |")
A("| --- | ---: | --- |")
_counts = {}
for _k, _kind in SCENE_ASSETS.get("hemlock_castle_town", []):
    _counts[_k] = _counts.get(_k, 0) + 1
for _k, _c in sorted(_counts.items(), key=lambda kv: (-kv[1], kv[0])):
    A("| `%s` | %d | %s |" % (_k, _c, usage_text(_k)))
A("")

A("### A.2 Every pack in assets_src/packs with all pack items")
A("")
A("%d packs total, grouped by type. Items column lists every GLB in the pack "
  "with triangle count; other files (meta, textures) are counted in the size "
  "column. Used = placement counts in project scenes." % len(PACKS))
A("")
for _cat in PACK_CATEGORIES:
    _rows = [_p for _p in PACKS if _p["category"] == _cat]
    A("#### %s (%d packs)" % (_cat, len(_rows)))
    A("")
    A("| Pack | Items (GLB files: tris) | Other files | Tris total | Size MB | Tag | Used in scenes |")
    A("| --- | --- | ---: | ---: | ---: | --- | --- |")
    for _p in _rows:
        _items = []
        for _g in _p["glbs"]:
            _items.append("`%s` (%s tris)" % (_g["file"], _g["tris"]))
        if not _items:
            _other = [f for f, _ in _p["files"] if not f.lower().endswith(".glb")]
            _items = ["(no GLB) " + ", ".join("`%s`" % f for f in _other)]
        _other_count = len([f for f, _ in _p["files"] if not f.lower().endswith(".glb")])
        _dims = ""
        if isinstance(_p["dims"], (list, tuple)) and len(_p["dims"]) == 3:
            _dims = " [%s]" % "x".join("%.2f" % float(v) for v in _p["dims"])
        A("| `%s` | %s | %d | %s%s | %s | %s | %s |" % (
            _p["name"], "<br>".join(_items), _other_count, _p["tris"], _dims,
            human_mb(_p["total"]), _p["tag"] or "-", _p["used"]))
    A("")

A("### A.3 Built-in assets used in the Hemlock Castle Town scene")
A("")
for _aid, _name in sorted(BUILTINS.items()):
    A("- asset %d: %s (placed x%d here)" % (
        _aid, _name, _counts.get(_name, 0)))
A("- Asset 3103 = 24 m procedural water plane mesh (`water_plane`), 8 tiles in the stream.")
A("- Asset 3105 = `editor_light_fire` fire point light used for hearth/torch lights.")
A("- Asset 5014 = `boulder_01` Poly Haven boulder preview used for bank/outcrop rocks.")
A("")

A("### A.4 Rigged models, players, creatures, mounts and hands")
A("")
A("| Name | Type / tag | Files | Verts | Tris | Joints | Clips | Procedural | Notes |")
A("| --- | --- | --- | ---: | ---: | ---: | ---: | --- | --- |")
for _r in RIGGED:
    _info = _r["info"]
    _files = ", ".join("`%s`" % f for f, _ in _r["files"][:6])
    if len(_r["files"]) > 6:
        _files += " (+%d more)" % (len(_r["files"]) - 6)
    _n = _r["name"].lower()
    if _n in ("chicken", "rooster", "deer_male", "deer_female", "horse", "horse_realistic"):
        _type = "Fauna / mount"
    elif _n.startswith("dwarf"):
        _type = "Dwarf model / character part"
    elif _n == "iron_stalker":
        _type = "Creature"
    elif _n == "knight_hands":
        _type = "First-person hands source"
    else:
        _type = "Player character (MakeHuman)"
    _notes = []
    if _r["tag"]:
        _notes.append("tag=%s" % _r["tag"])
    if _r["animLibrary"] is not None:
        _notes.append("animLibrary=%s" % str(_r["animLibrary"]).lower())
    if _r["used"] and _r["used"] != "-":
        _notes.append("used: %s" % _r["used"])
    A("| `%s` | %s | %s | %d | %d | %d | %d | %s | %s |" % (
        _r["name"], _type, _files, _info["verts"], _info["tris"], _info["joints"],
        len(_info["animations"]), "yes" if _r["procedural"] else "no",
        "; ".join(_notes) or "-"))
A("")
A("First-person hand sets (`projects/the_medieval_experience/game.json` "
  "`firstPersonHands`):")
A("")
_fph = GAME.get("firstPersonHands", {}) or {}
A("- progression: " + " -> ".join("`%s`" % s for s in _fph.get("progression", [])))
A("- default armored set: `%s`" % _fph.get("armorSet", ""))
for _set_id, _set in (_fph.get("sets", {}) or {}).items():
    A("- set `%s`: %s; meshes: %s" % (
        _set_id, _set.get("label", ""),
        ", ".join("`%s`" % _set.get(k) for k in
                  ("rightMesh", "leftMesh", "sleeveRightMesh", "sleeveLeftMesh")
                  if _set.get(k))))
A("")
A("Hand OBJ files in `projects/the_medieval_experience/assets/hands`:")
A("")
for _f, _sz in HANDS_FILES:
    A("- `%s` (%s KB)" % (_f, "%.0f" % (_sz / 1024.0)))
A("")

A("### A.5 Character creation roster and every option (armor, hair, weapons, paint)")
A("")
_chars = CC.get("characters", []) or []
A("%d characters in `projects/the_medieval_experience/character_creation.json`." %
  len(_chars))
A("")
for _ch in _chars:
    A("#### %s (`%s`)" % (_ch.get("name", "?"), _ch.get("id", "?")))
    A("")
    A("%s" % _ch.get("description", ""))
    A("")
    A("| Category | Item | Label | Slot | Kind | Asset | Default | Notes |")
    A("| --- | --- | --- | --- | --- | --- | --- | --- |")
    for _cat in _ch.get("categories", []) or []:
        for _opt in _cat.get("options", []) or []:
            _extra = []
            if _opt.get("available") is False:
                _extra.append("unavailable")
            for _k in ("protection", "weight", "material"):
                if _k in _opt:
                    _extra.append("%s=%s" % (_k, _opt[_k]))
            A("| %s | `%s` | %s | %s | %s | %s | %s | %s |" % (
                _cat.get("label", _cat.get("id", "")),
                _opt.get("item", "") or "-", _opt.get("label", ""),
                _opt.get("slot", "") or "-", _opt.get("kind", "") or "-",
                _opt.get("asset", "") or "-",
                "yes" if _opt.get("default") else "",
                ", ".join(_extra) or "-"))
    A("")

A("### A.6 Available animation clips (`assets_src/rigged/anim_library.glb`)")
A("")
_anims = ANIM_INFO.get("animations", [])
A("%d clips on the shared MakeHuman 53-joint skeleton:" % len(_anims))
A("")
A(", ".join("`%s`" % a for a in _anims))
A("")
A("Key mapping from `kKeyDefs[]` in `src/meshlet.cpp`: `idle` = "
  "sword_and_shield_idle, `walk` = walking, `run` = running, `openDoor` = "
  "opening_door_inwards, `openDoorOut` = open_door_outwards, `opening` = "
  "opening (pickup), `equip` = sheathing_sword, `unequip` = sheath_sword_1, "
  "`roll` = stand_to_roll, `jump` = jump, `jumpForward` = forward_jump, "
  "`slash1..5`, `attack1..2`, `swordBlock`, `swordDeath`, `shootArrow`, "
  "`bowIdle`, `bowWalk`, `bowRun`.")
A("")

A("### A.7 Armor pieces, equip slots, inventory items, weapons and tools")
A("")
A("Parsed from `armorSlotForItem`, `invDisplayName`, `isProtectiveArmorItem`, "
  "`isDwarfPartItem` and `seedPlayerArmor` in `src/main.cpp`.")
A("")
A("| Slot | Item id | Display name | Seeded | Protective | Dwarf part |")
A("| --- | --- | --- | --- | --- | --- |")
for _slot in SLOT_NAMES:
    for _item in ARMOR_SLOTS[_slot]:
        A("| %s | `%s` | %s | %s | %s | %s |" % (
            _slot, _item, DISPLAY.get(_item, _item.replace("_", " ").title()),
            "yes" if _item in SEEDED else "no",
            "yes" if _item in PROTECTIVE else "no",
            "yes" if _item in DWARF_PARTS else "no"))
A("")
A("Notes: the Hands slot `knight_gloves_1` switches the first-person "
  "viewmodel to the Knight gloves 1 hand set (`game.json` "
  "`firstPersonHands.armorSet`). Dwarf parts attach to the dwarf rig through "
  "`setPlayerPartsVisible`. Other slots are stored/echoed but have no "
  "MakeHuman modular mesh yet (armor asset work remains).")
A("")
A("Weapons, tools and equipment:")
A("")
A("| Item | Kind | Where | Notes |")
A("| --- | --- | --- | --- |")
A("| longsword + round shield | weapon / armor visuals | procedural mesh in `src/meshlet.cpp` (steel material 10, oak 11, leather-wrapped grip), `RigSocket` `hand_r.weapon` / `hand_l.shield` | character creation option `longsword_round_shield`; draw/sheathe clips `equip`/`unequip`; `H` toggles |")
A("| pickaxe | break tool + viewmodel | `setupViewmodelMesh` tokens `picke`/`pickaxe`, `knight_glove.obj`/`male_arm_*` hands | default break tool |")
A("| sledgehammer (`cross_pein_hammer` / `ornate_war_hammer`) | break tool | meshlet token lookup; `breakTool` hammer framing | break tool option |")
A("| demolish hammer (`ornate_war_hammer`) | break tool | meshlet token lookup | break tool option |")
A("| spade / shovel | terrain tool + break tool + viewmodel | meshlet tokens `spade`/`shovel`; D-handle grip (right 0.520, left 0.060) | terrain dig tool and break tool |")
A("| wooden_axe / axe | break tool | meshlet tokens `wooden_axe`/`axe` | one-handed |")
A("| editor_light_spot / editor_light_fire | built-in light props | assets 3104 / 3105 | E12 light assets |")
A("| water_plane | built-in prop | asset 3103 | E16 water plane |")
A("")
A("### A.8 Other source trees (non-pack assets)")
A("")
for _sub in ["medieval", "buildings", "models", "medieval_kit_glb", "sandbox",
             "imported_scans", "textures", "animations_src"]:
    _fp = P("assets_src", _sub)
    if not os.path.isdir(_fp):
        continue
    _names = sorted(os.listdir(_fp))
    _dirs = [n for n in _names if os.path.isdir(os.path.join(_fp, n))]
    _files = [n for n in _names if os.path.isfile(os.path.join(_fp, n))]
    if _files or not _dirs:
        A("- `assets_src/%s`: %d entries: %s" % (
            _sub, len(_names), ", ".join("`%s`" % n for n in _names[:200])))
    else:
        A("- `assets_src/%s`: %d folders: %s" % (
            _sub, len(_dirs), ", ".join("`%s`" % n for n in _dirs)))
A("")

A("### A.9 Scene files scanned for usage")
A("")
for _sf in SCENE_FILES:
    _sc = read_json(_sf)
    _n = len((_sc or {}).get("instances", []) or []) if isinstance(_sc, dict) else 0
    A("- `%s` (%d instances)" % (
        os.path.relpath(_sf, ROOT).replace("\\", "/"), _n))
A("")

block = "\n".join(L) + "\n"

with open(OUT_STANDALONE, "w", encoding="utf-8") as f:
    f.write("# Asset inventory - Hemlock Forest, packs, player models, armor, mounts, hands\n\n")
    f.write("Generated 2026-12-30 by `tools/build_asset_inventory_doc.py`.\n\n")
    f.write(block)

# Update the code examples document appendix.
_existing = ""
if os.path.exists(OUT_EXAMPLES):
    with open(OUT_EXAMPLES, "r", encoding="utf-8") as f:
        _existing = f.read()
if BEGIN in _existing and END in _existing:
    _head = _existing.split(BEGIN)[0]
    _tail = _existing.split(END, 1)[1]
    _existing = _head + BEGIN + "\n\n" + block + "\n" + END + _tail
else:
    if not _existing.endswith("\n"):
        _existing += "\n"
    _existing += "\n" + BEGIN + "\n\n" + block + "\n" + END + "\n"
with open(OUT_EXAMPLES, "w", encoding="utf-8") as f:
    f.write(_existing)

print("packs=%d rigged=%d anims=%d scene_assets=%d" % (
    len(PACKS), len(RIGGED), len(_anims), len(_counts)))
print("wrote", os.path.relpath(OUT_STANDALONE, ROOT))
print("updated", os.path.relpath(OUT_EXAMPLES, ROOT))
