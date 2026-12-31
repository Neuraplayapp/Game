#!/usr/bin/env python3
"""Engineered prompts for the TRELLIS.2 pipeline (SD3.5 reference -> 3D PBR asset).

Prompt order matters: SD3.5 conditions on CLIP-L/CLIP-G (77 tokens) AND T5-XXL
(256 tokens). Anything after token ~77 is invisible to CLIP, which is what
controls composition (camera, isolation, background). So every prompt starts
with the isolation/framing sentence, then the piece and style, then the
surface detail and a final quality tail:

  1. FRAMING  - "isolated museum product photograph of a single X, centred on
                a plain seamless light-grey studio background, full object in
                frame, soft even light" (first ~30 tokens, always seen by CLIP)
  2. SUBJECT  - exactly what piece it is, view and silhouette
  3. STYLE    - named style: metal finish, emblem, engraving, trim, era
  4. ISOLATION- "only the X alone, empty inside, no body, no neighbouring
                pieces" (prevents a helm rendering on a cuirass, etc.)
  5. DETAIL   - production-grade surface description + 4k macro tail

Negatives strip people, mannequins, stands, neighbouring armour and scene
backgrounds. Job dicts carry the engine contract (`equip` block with
character/partCategory/equipSlot/itemId/displayName for character parts,
itemId/displayName for weapons and shields, supportTag for props/cliffs).
Run tools/build_trellis_jobs.py to regenerate the job JSON files.
"""
from __future__ import annotations

# --------------------------------------------------------------------------- framing

FRAME_ARMOR = (
    "isolated museum product photograph of a single {noun} alone, centred and complete in frame "
    "with even margins, plain seamless neutral light-grey studio background, softbox product "
    "photography, soft even diffused lighting, no cast shadow, no stand, no props, no text"
)

FRAME_CLIFF = (
    "isolated photogrammetry scan of a single upright natural rock formation alone, centred and "
    "complete in frame with even margins, three-quarter view from slightly above, plain seamless "
    "neutral light-grey studio background, soft overcast daylight, well-lit with clear colour and "
    "texture, no sky, no horizon, no ground plane, no water, no props"
)

FRAME_CLIFF_WALL = (
    "isolated photogrammetry scan of a tall towering natural cliff wall formation alone, a wide "
    "vertical rock face standing upright, centred and complete in frame with even margins, three-quarter "
    "view from slightly below, plain seamless neutral light-grey studio background, soft overcast "
    "daylight, well-lit with clear colour and texture, no sky, no horizon, no ground plane, no water, "
    "no props"
)

FRAME_SEABED = (
    "isolated photogrammetry scan of a single natural seabed rock formation alone, centred and "
    "complete in frame with even margins, three-quarter view from slightly above, plain seamless "
    "neutral light-grey studio background, soft overcast daylight, no sky, no horizon, no ground "
    "plane, no tank, photographed out of water, no props"
)

TAIL_ARMOR = "ultra-detailed 4k photorealistic conservation photograph, tack-sharp macro focus"
TAIL_CLIFF = "ultra-detailed weathered rock micro-detail, 8k photorealistic, tack-sharp focus"

# --------------------------------------------------------------------------- wear / detail

METAL_DETAIL_ARMOR = (
    "physically accurate metal reflections, battle-worn micro-scratches and edge nicks, "
    "faint tarnish in the recesses, crisp bevels, riveted leather straps and buckles, "
    "rich contrast between bright polished gold and dark steel"
)

METAL_DETAIL_WEAPON = (
    "physically accurate metal reflections, battle-worn micro-scratches and edge nicks, "
    "faint tarnish in the recesses, crisp bevels, rich contrast between bright polished gold and dark steel"
)

ROCK_DETAIL = (
    "no straight edges, layered erosion strata, deep irregular cracks, weathered fracture faces, "
    "tiny pits and mineral flecks, soft height-blended transitions, varied natural surface colour"
)

# --------------------------------------------------------------------------- styles

STYLES = {
    "gilded_cross": {
        "styleName": "Gilded Cross - blackened steel + rich gold filigree",
        "era": "gothic 14th-century",
        "material": "black oil-quenched steel with a deep blue-black finish and bright polished bevels",
        "motif": "a raised polished gold cross emblem and rich hand-chased gold filigree scrollwork",
        "trim": "gilded rivets, gold-inlaid engraved borders and worn brass buckles",
        "trimMetal": "gold-inlaid engraved borders and warm brass fittings",
    },
    "black_sun": {
        "styleName": "Black Sun - blackened steel + antique brass sunburst",
        "era": "gothic 15th-century",
        "material": "blackened satin-finish steel with darkened recesses and worn steel-highlighted edges",
        "motif": "a golden sunburst emblem with radiating chased rays and antique brass filigree engraving",
        "trim": "antique brass trim, brass rivets and blackened mail gussets at the joints",
        "trimMetal": "antique brass trim and brass rivets",
    },
    "royal_lion": {
        "styleName": "Royal Lion - dark polished steel + golden lion",
        "era": "ceremonial 15th-century paladin",
        "material": "dark mirror-polished steel with brilliant bevels and fine use scratches",
        "motif": "a raised golden heraldic lion rampant emblem surrounded by gold filigree borders",
        "trim": "gilded borders, gilded rivets and regal gold accents",
        "trimMetal": "gilded engraved borders and regal gold accents",
    },
    "bright_steel": {
        "styleName": "Bright Steel - polished silver steel + gold details",
        "era": "15th-century",
        "material": "bright polished silver steel with mirror-bright highlights, cool blue-white reflections and "
                    "light hand-polished wear",
        "motif": "raised polished gold heraldic ornaments, scrolling grapevine gold filigree engraving and "
                 "gold-inlaid ornamental borders",
        "trim": "gilded rivets, gold-inlaid engraved borders and warm brass buckles",
        "trimMetal": "gilded engraved borders and warm brass fittings",
    },
    "plain_steel": {
        "styleName": "Plain Steel - polished silver steel, unadorned",
        "era": "15th-century",
        "material": "plain bright polished silver steel with soft hammer marks and cool mirror highlights",
        "motif": "no engraved ornament, plain smooth unadorned faces with simple rolled edges and a single line of rivets",
        "trim": "plain steel rivets, simple rolled borders and dark leather straps",
        "trimMetal": "plain steel rivets and rolled borders",
    },
}

# --------------------------------------------------------------------------- armour pieces

ARMOR_PIECES = {
    "head": {
        "name": "helm", "height": 0.36, "label": "great helm", "noun": "great helm",
        "subject": "an ornate medieval {era} knight great helm, closed barrel-shaped helmet with narrow eye slits, "
                   "a raised central crest ridge and breathing holes, symmetrical straight-on front view",
        "only": "only the helmet alone, empty hollow interior, no head, no shoulders, no cuirass, no breastplate, "
                "no pauldrons, no chainmail, no gorget",
        "neg": "bust, shoulders, cuirass, breastplate, pauldrons, chainmail, gorget, hanger",
    },
    "chest": {
        "name": "cuirass", "height": 0.62, "label": "cuirass", "noun": "cuirass breastplate",
        "subject": "an ornate medieval {era} knight cuirass breastplate with overlapping plackart and faulds, "
                   "sculpted anatomical torso plate with open armhole cut-outs, symmetrical straight-on front view",
        "only": "only the torso plate alone, open at the neck and armholes, no arms, no shoulders, no pauldrons, "
                "no head, no helmet, no legs, no body, no mannequin torso",
        "neg": "arms, shoulders, pauldrons, helmet, head, legs, mannequin torso, bust",
    },
    "shoulders": {
        "name": "pauldron", "height": 0.30, "label": "spaulder", "noun": "spaulder",
        "subject": "a single ornate medieval {era} spaulder shoulder guard, a smooth domed bright polished silver "
                   "steel cap of three overlapping curved lames with a crisp gold-rolled rim and one small neat gold "
                   "leaf badge on the crown, clean rivet line and a short leather strap, standing alone as a small "
                   "rounded dome shell, three-quarter front view",
        "only": "only the one domed shoulder guard alone, small and complete inside the frame with wide margins, "
                "no arms, no hands, no torso, no breastplate, no helmet, no body, no pair, no second plate",
        "neg": "pair, two plates, arms, hands, torso, cuirass, breastplate, helmet, head, body, cropped, cut off at "
               "frame edge, lumpy blobs, rust, brown corrosion, grime, dirty, ornate crest, filigree blob",
    },
    "hands": {
        "name": "gauntlet", "height": 0.32, "label": "gauntlet pair", "noun": "matching pair of gauntlets",
        "subject": "a matching left and right pair of ornate medieval {era} knight gauntlets, articulated finger lames, "
                   "flared cuffs and plated knuckles, symmetrical straight-on front view",
        "only": "only the pair of armoured gloves alone, empty inside, no hands, no fingers, no arms, no body",
        "neg": "hands, arms, fingers, wrists, body, person",
    },
    "legs": {
        "name": "legs", "height": 0.62, "label": "leg harness", "noun": "matching pair of leg harnesses",
        "subject": "a matching left and right pair of ornate medieval {era} knight leg harnesses, cuisses with poleyn "
                   "knee cops and greaves, symmetrical straight-on front view",
        "only": "only the pair of leg plates alone, hollow empty interior, no legs, no feet, no boots, no torso, no body",
        "neg": "legs, feet, boots, torso, cuirass, body, person",
    },
    "feet": {
        "name": "boots", "height": 0.30, "label": "sabatons", "noun": "matching pair of sabatons",
        "subject": "a matching left and right pair of ornate medieval {era} knight sabatons, articulated armoured boots "
                   "with overlapping lames and pointed toes, symmetrical straight-on front view",
        "only": "only the pair of armoured boots alone, hollow empty interior, no feet, no legs, no greaves, no body",
        "neg": "feet, legs, greaves, body, person",
    },
    "waist": {
        "name": "tassets", "height": 0.45, "label": "tasset belt", "noun": "tasset belt",
        "subject": "an ornate medieval {era} knight tasset belt, riveted leather belt with hanging steel tassets and a "
                   "decorative buckle, symmetrical straight-on front view",
        "only": "only the belt and hanging tassets alone, no torso, no chest plate, no legs, no body",
        "neg": "torso, cuirass, breastplate, legs, body, person",
    },
    "back": {
        "name": "backplate", "height": 0.60, "label": "backplate", "noun": "backplate",
        "subject": "an ornate medieval {era} knight backplate with shoulder straps and waist lames, "
                   "symmetrical straight-on front view",
        "only": "only the back plate alone, hollow empty interior, no front breastplate, no arms, no shoulders, "
                "no pauldrons, no body",
        "neg": "breastplate, cuirass, arms, shoulders, pauldrons, body, person",
    },
}

ARMOR_ORDER = ("head", "chest", "shoulders", "hands", "legs", "feet", "waist", "back")

# Period-accurate helmet forms used in addition to the great helm of each set.
HELM_VARIANTS = [
    {
        "name": "bascinet", "label": "bascinet",
        "subject": "an ornate medieval {era} knight bascinet helmet with a rounded pointed skull, an attached hinged "
                   "snout visor with breathing holes, and an aventail mail curtain hanging at the back, symmetrical "
                   "straight-on front view",
        "only": "only the helmet alone, empty hollow interior, no head, no shoulders, no cuirass, no breastplate",
        "neg": "bust, shoulders, cuirass, breastplate, pauldrons, body, face",
    },
    {
        "name": "armet", "label": "armet",
        "subject": "an ornate medieval {era} knight armet close helmet with a rounded skull, two hinged cheekpieces "
                   "meeting at the front, a pointed visor with a bellows ridge and a wrapped neck guard, symmetrical "
                   "straight-on front view",
        "only": "only the helmet alone, empty hollow interior, no head, no shoulders, no cuirass, no breastplate",
        "neg": "bust, shoulders, cuirass, breastplate, pauldrons, body, face",
    },
    {
        "name": "sallet", "label": "sallet",
        "subject": "an ornate medieval {era} knight sallet helmet with a smooth rounded skull, a long swept tail neck "
                   "guard and a movable visor bar, symmetrical straight-on front view",
        "only": "only the helmet alone, empty hollow interior, no head, no shoulders, no cuirass, no breastplate",
        "neg": "bust, shoulders, cuirass, breastplate, pauldrons, body, face",
    },
    {
        "name": "barbute", "label": "barbute",
        "subject": "an ornate medieval {era} knight barbute helmet with a tall rounded skull and a Y-shaped open face "
                   "opening with a raised brow ridge, symmetrical straight-on front view",
        "only": "only the helmet alone, empty hollow interior, no head, no face, no shoulders, no cuirass",
        "neg": "bust, shoulders, cuirass, breastplate, pauldrons, body, face",
    },
    {
        "name": "kettlehat", "label": "kettle hat",
        "subject": "an ornate medieval {era} knight kettle hat helmet with a wide down-sloping brim, a low rounded "
                   "crown and a decorated brow band, symmetrical straight-on front view",
        "only": "only the helmet alone, empty hollow interior, no head, no face, no shoulders, no cuirass",
        "neg": "bust, shoulders, cuirass, breastplate, body, face",
    },
]

NEG_ARMOR = (
    "person, human, body, head, face, hand, arm, leg, mannequin, display stand, hanger, pedestal, "
    "cloth drape, multiple separate objects, collection, grid, collage, text, letters, logo, watermark, "
    "label, blurry, out of focus, low resolution, flat lighting, harsh shadow, cartoon, illustration, "
    "painting, concept art, low poly, plastic, toy, chrome mirror, rusty junk, cropped, cut off, "
    "border, frame, split view, duplicate"
)

NEG_CHARACTER_BASE = (
    "clothes, clothing, armour, armor, helmet, weapons, sword, shield, cloth, drapery, "
    "text, watermark, logo, blurry, out of focus, low resolution, harsh shadow, cartoon, illustration, "
    "painting, concept art, low poly, plastic, toy, cropped, cut off head, cut off feet, border, frame, "
    "split view, multiple people, two people, deformed, extra limbs, extra fingers"
)

NEG_CHARACTER_ARMED = (
    "nude, bare skin, bare body, text, watermark, logo, blurry, out of focus, low resolution, harsh shadow, "
    "cartoon, illustration, painting, concept art, low poly, plastic, toy, cropped, cut off head, cut off feet, "
    "border, frame, split view, multiple people, two people, deformed, extra limbs, extra fingers"
)

# --------------------------------------------------------------------------- weapons

WEAPON_NEG_EXTRA = ", hand, arm, scabbard, sheath, crossed weapons, extra weapons, table, floor"

WEAPONS = [
    {
        "name": "weapon_gilded_cross_longsword", "style": "gilded_cross", "height": 1.20,
        "flipVertical": True, "itemId": "weapon_gilded_cross_longsword",
        "displayName": "Gilded Cross longsword", "noun": "longsword",
        "subject": "an ornate medieval {era} knight longsword standing perfectly upright with the blade point up and "
                   "pommel down, long straight double-edged steel blade with a central fuller, straight crossguard, "
                   "leather-wrapped grip and faceted pommel, full length visible, straight-on front view",
        "placement": "engraved along the fuller and on the crossguard and pommel",
        "only": "only the sword alone, no scabbard, no hand, no stand",
    },
    {
        "name": "weapon_black_sun_battleaxe", "style": "black_sun", "height": 0.95,
        "flipVertical": False, "itemId": "weapon_black_sun_battleaxe",
        "displayName": "Black Sun battle axe", "noun": "battle axe",
        "subject": "an ornate medieval {era} knight single-headed battle axe standing perfectly upright with the head "
                   "at the top, curved bearded steel blade with a back spike, reinforced socket, dark hardwood shaft "
                   "with leather wrap and steel langets, full length visible, straight-on front view",
        "placement": "on the axe cheek and collar",
        "only": "only the axe alone, no hand, no stand, no extra weapons",
    },
    {
        "name": "weapon_black_sun_flanged_mace", "style": "black_sun", "height": 0.85,
        "flipVertical": False, "itemId": "weapon_black_sun_flanged_mace",
        "displayName": "Black Sun flanged mace", "noun": "flanged mace",
        "subject": "an ornate medieval {era} knight flanged mace standing upright with the head at the top, radial "
                   "steel flanges around a decorated central core, reinforced collar, steel-bound shaft with leather "
                   "grip and ring pommel, full length visible, straight-on front view",
        "placement": "on the collar and the flange bases",
        "only": "only the mace alone, no hand, no stand, no extra weapons",
    },
    {
        "name": "weapon_royal_lion_dagger", "style": "royal_lion", "height": 0.45,
        "flipVertical": True, "itemId": "weapon_royal_lion_dagger",
        "displayName": "Royal Lion rondel dagger", "noun": "rondel dagger",
        "subject": "an ornate royal medieval {era} rondel dagger standing upright with the blade point up, broad "
                   "tapered steel blade, disc guard, ribbed grip and disc pommel, full length visible, straight-on "
                   "front view",
        "placement": "on the guard and pommel",
        "only": "only the dagger alone, no sheath, no hand, no stand, no extra weapons",
    },
    {
        "name": "weapon_royal_lion_spear", "style": "royal_lion", "height": 1.90,
        "flipVertical": True, "itemId": "weapon_royal_lion_spear",
        "displayName": "Royal Lion knightly spear", "noun": "knightly spear",
        "subject": "an ornate royal medieval {era} knightly spear standing perfectly upright with the leaf-shaped "
                   "steel spearhead at the top, winged socket, dark ashwood shaft with leather grip wrap and gold "
                   "ferrules, full length visible, straight-on front view",
        "placement": "on the socket and ferrules",
        "only": "only the spear alone, no hand, no stand, no extra weapons",
    },
    {
        "name": "weapon_gilded_cross_warhammer", "style": "gilded_cross", "height": 0.95,
        "flipVertical": False, "itemId": "weapon_gilded_cross_warhammer",
        "displayName": "Gilded Cross war hammer", "noun": "war hammer",
        "subject": "an ornate medieval {era} knight war hammer standing upright with the head at the top, heavy beaked "
                   "steel head with a flat striking face and a fluke spike, steel langets on a hardwood shaft with "
                   "leather grip and steel pommel, full length visible, straight-on front view",
        "placement": "on the hammer cheeks and shaft collars",
        "only": "only the war hammer alone, no hand, no stand, no extra weapons",
    },
    {
        "name": "weapon_bright_steel_longsword", "style": "bright_steel", "height": 1.25,
        "flipVertical": True, "itemId": "weapon_bright_steel_longsword",
        "displayName": "Bright Steel longsword", "noun": "longsword",
        "subject": "an ornate medieval {era} knight longsword standing perfectly upright with the blade point up and "
                   "pommel down, long straight double-edged steel blade with a central fuller and a raised gold heraldic "
                   "ornament, elegant swept crossguard with gold-inlaid scrollwork, leather-wrapped grip and faceted "
                   "steel pommel with a gold boss, full length visible, straight-on front view",
        "placement": "engraved along the fuller and on the crossguard and pommel",
        "only": "only the sword alone, no scabbard, no hand, no stand",
    },
    {
        "name": "weapon_bright_steel_poleaxe", "style": "bright_steel", "height": 1.70,
        "flipVertical": True, "itemId": "weapon_bright_steel_poleaxe",
        "displayName": "Bright Steel poleaxe", "noun": "poleaxe",
        "subject": "an ornate medieval {era} knight poleaxe standing perfectly upright with the head at the top, "
                   "polished steel axe blade with a beaked rear fluke and a tall top spike, gold-inlaid socket with "
                   "riveted steel langets on a dark oak shaft with leather grip and steel butt cap, full length "
                   "visible, straight-on front view",
        "placement": "on the socket, langets and blade cheek",
        "only": "only the poleaxe alone, no hand, no stand, no extra weapons",
    },
    # Plain steel sword family: five period variations.
    {
        "name": "weapon_plain_steel_sword_arming", "style": "plain_steel", "height": 0.95,
        "flipVertical": False, "itemId": "weapon_plain_steel_sword_arming",
        "displayName": "Plain Steel arming sword", "noun": "arming sword",
        "subject": "a plain medieval {era} knight arming sword standing upright with the blade point up, straight "
                   "single-handed double-edged steel blade with a central fuller, short straight crossguard, "
                   "leather-wrapped grip and round disc pommel, full length visible, straight-on front view",
        "placement": "along the fuller",
        "only": "only the sword alone, no scabbard, no hand, no stand",
    },
    {
        "name": "weapon_plain_steel_sword_longsword", "style": "plain_steel", "height": 1.20,
        "flipVertical": False, "itemId": "weapon_plain_steel_sword_longsword",
        "displayName": "Plain Steel longsword", "noun": "longsword",
        "subject": "a plain medieval {era} knight longsword standing upright with the blade point up, long straight "
                   "double-edged steel blade with a central fuller, straight crossguard with slight quillons, "
                   "long leather-wrapped two-hand grip and faceted pommel, full length visible, straight-on front view",
        "placement": "along the fuller",
        "only": "only the sword alone, no scabbard, no hand, no stand",
    },
    {
        "name": "weapon_plain_steel_sword_bastard", "style": "plain_steel", "height": 1.35,
        "flipVertical": False, "itemId": "weapon_plain_steel_sword_bastard",
        "displayName": "Plain Steel bastard sword", "noun": "bastard sword",
        "subject": "a plain medieval {era} hand-and-a-half bastard sword standing upright with the blade point up, "
                   "tapered double-edged steel blade with a pronounced central ridge, gently curved crossguard with "
                   "ringed quillons, leather-wrapped grip with a steel ring and pear pommel, full length visible, "
                   "straight-on front view",
        "placement": "along the blade ridge",
        "only": "only the sword alone, no scabbard, no hand, no stand",
    },
    {
        "name": "weapon_plain_steel_sword_greatsword", "style": "plain_steel", "height": 1.75,
        "flipVertical": False, "itemId": "weapon_plain_steel_sword_greatsword",
        "displayName": "Plain Steel greatsword", "noun": "greatsword",
        "subject": "a plain medieval {era} two-handed greatsword standing upright with the blade point up, very long "
                   "broad double-edged steel blade with a central fuller, wide crossguard with side rings, long "
                   "leather-wrapped grip and heavy faceted pommel, full length visible, straight-on front view",
        "placement": "along the fuller",
        "only": "only the greatsword alone, no scabbard, no hand, no stand",
    },
    {
        "name": "weapon_plain_steel_sword_falchion", "style": "plain_steel", "height": 0.90,
        "flipVertical": False, "itemId": "weapon_plain_steel_sword_falchion",
        "displayName": "Plain Steel falchion", "noun": "falchion",
        "subject": "a plain medieval {era} falchion sword standing upright with the blade point up, single-edged "
                   "heavy cleaver blade widening toward a clipped point, curved steel crossguard, leather-wrapped "
                   "grip and steel pommel, full length visible, straight-on front view",
        "placement": "along the blade back",
        "only": "only the falchion alone, no scabbard, no hand, no stand",
    },
    # Plain steel spear family: three period variations.
    {
        "name": "weapon_plain_steel_spear_short", "style": "plain_steel", "height": 1.45,
        "flipVertical": False, "itemId": "weapon_plain_steel_spear_short",
        "displayName": "Plain Steel short spear", "noun": "short spear",
        "subject": "a plain medieval {era} short spear standing perfectly upright with the leaf-shaped steel "
                   "spearhead at the top, steel socket on a straight ashwood shaft with leather grip wrap and steel "
                   "butt cap, full length visible, straight-on front view",
        "placement": "on the socket",
        "only": "only the spear alone, no hand, no stand, no extra weapons",
    },
    {
        "name": "weapon_plain_steel_spear_boar", "style": "plain_steel", "height": 1.85,
        "flipVertical": False, "itemId": "weapon_plain_steel_spear_boar",
        "displayName": "Plain Steel boar spear", "noun": "boar spear",
        "subject": "a plain medieval {era} boar spear standing perfectly upright with a broad barbed steel "
                   "spearhead at the top, a short steel crossbar below the head, socketed on a thick ashwood shaft "
                   "with leather wrap and steel ferrule, full length visible, straight-on front view",
        "placement": "on the socket",
        "only": "only the spear alone, no hand, no stand, no extra weapons",
    },
    {
        "name": "weapon_plain_steel_spear_pike", "style": "plain_steel", "height": 2.20,
        "flipVertical": False, "itemId": "weapon_plain_steel_spear_pike",
        "displayName": "Plain Steel pike", "noun": "pike",
        "subject": "a plain medieval {era} infantry pike standing perfectly upright with a long slender square "
                   "steel spike head at the top, small side lugs, steel langets on a very long straight ashwood shaft "
                   "with grip tape, full length visible, straight-on front view",
        "placement": "on the langets",
        "only": "only the pike alone, no hand, no stand, no extra weapons",
    },
]

# --------------------------------------------------------------------------- shields

SHIELD_NEG_EXTRA = ", hand, arm, person, extra shields, crossed swords, sword blade"

SHIELDS = [
    {
        "name": "shield_gilded_cross_kite", "style": "gilded_cross", "height": 1.00,
        "itemId": "shield_gilded_cross_kite", "displayName": "Gilded Cross kite shield", "noun": "kite shield",
        "subject": "an ornate medieval {era} knight kite shield facing the camera upright, tall curved kite-heater "
                   "silhouette with a gently bowed face, steel rim with rivets and a central boss",
        "placement": "across the shield face",
        "only": "only the shield alone, no person, no arm, no straps on the front",
    },
    {
        "name": "shield_black_sun_heater", "style": "black_sun", "height": 0.82,
        "itemId": "shield_black_sun_heater", "displayName": "Black Sun heater shield", "noun": "heater shield",
        "subject": "an ornate medieval {era} knight heater shield facing the camera upright, classic flat-topped "
                   "curved-bottom knight silhouette with a gently bowed face, steel rim with rivets and reinforced "
                   "corners",
        "placement": "across the shield face",
        "only": "only the shield alone, no person, no arm, no straps on the front",
    },
    {
        "name": "shield_royal_lion_round", "style": "royal_lion", "height": 0.80,
        "itemId": "shield_royal_lion_round", "displayName": "Royal Lion round shield", "noun": "round shield",
        "subject": "an ornate royal medieval {era} round shield facing the camera upright, slightly domed circular "
                   "face with a raised steel boss and riveted steel rim",
        "placement": "across the shield face",
        "only": "only the shield alone, no person, no arm, no straps on the front",
    },
    {
        "name": "shield_bright_steel_heater", "style": "bright_steel", "height": 0.86,
        "itemId": "shield_bright_steel_heater", "displayName": "Bright Steel heater shield", "noun": "heater shield",
        "subject": "an ornate medieval {era} knight heater shield facing the camera upright, classic flat-topped "
                   "curved-bottom silhouette with a gently bowed polished bright steel face, gold-trimmed riveted "
                   "steel rim and reinforced corners",
        "placement": "across the shield face",
        "only": "only the shield alone, no person, no arm, no straps on the front",
    },
]

# --------------------------------------------------------------------------- cliffs / terrain

CLIFF_WALLS = [
    {
        "name": "cliff_wall_giant_a", "height": 15.0,
        "subject": "a tall freestanding cliff wall section of massive layered grey-ochre sandstone, a towering "
                   "broken rock wall with a ragged top crest and visible side edges, deep vertical fissures, "
                   "ledges, overhangs and buttresses, weathered horizontal strata, patches of green moss and "
                   "orange lichen, talus ledges at the base, the whole wall visible with grey background around "
                   "it, tall broken cliff wall chunk",
    },
    {
        "name": "cliff_wall_coastal_b", "height": 12.0,
        "subject": "a tall freestanding coastal cliff wall chunk of dark slate and greywacke rock, wave-eroded "
                   "horizontal strata, an undercut wave-cut notch at the base, wet glistening lower rock with "
                   "barnacle and mussel clusters, dark kelp draped on the lower ledges, white salt streaks and "
                   "orange lichen, ragged top crest and visible side edges, the whole wall visible with grey "
                   "background around it, tall broken cliff wall chunk",
    },
    {
        "name": "cliff_wall_gorge_c", "height": 10.0,
        "subject": "a tall freestanding gorge cliff wall section of steep limestone and shale layers, sliced by a "
                   "water-worn vertical channel, cavernous overhangs and rounded pockets, green fern and moss "
                   "tufts in the damp cracks, pale sunlit rock faces, ragged top crest and visible side edges, "
                   "the whole cliff visible with grey background around it, tall rugged cliff wall chunk",
    },
    {
        "name": "cliff_escarpment_d", "height": 14.0,
        "subject": "a tall freestanding escarpment cliff wall of blocky stratified sandstone towers and buttresses, "
                   "broken ledges with grass tufts, weathered deep cracks and fallen boulders at the base, "
                   "sunlit ochre and grey strata, ragged top crest and visible side edges, the whole formation "
                   "visible with grey background around it, tall cliff wall chunk",
    },
]

CLIFF_NEG = (
    "man-made structure, wall, building, brick, concrete, road, fence, person, animal, boat, "
    "sky, clouds, horizon, landscape scene, ocean, sea, waves, beach, grass field, forest, "
    "multiple separate rocks, floating rock, blurry, out of focus, low resolution, text, watermark, "
    "cartoon, illustration, painting, concept art, low poly, flat shading, smooth plastic, "
    "cropped, cut off, border, frame, grid, collage, close-up wall, cliff face filling frame"
)

SEABED_NEG = CLIFF_NEG + ", fish, diver, aquarium tank, bubbles, ocean scene, spheres, balls, perfect round balls, marbles"

CLIFFS = [
    {
        "name": "cliff_sea_stack_a", "height": 9.0,
        "subject": "a towering weathered basalt sea stack, columnar-jointed volcanic rock column with eroded "
                   "horizontal strata, deep vertical cracks and a wave-cut notch at the base, wet dark stone and "
                   "patches of green moss and orange lichen, sheer cliff pinnacle, jagged organic silhouette",
    },
    {
        "name": "cliff_wall_a", "height": 5.5,
        "subject": "a massive weathered basalt cliff crag, steep jagged rock wall of layered fractured stone, "
                   "ledges with moss patches and thin grass tufts, natural mountain cliff face, irregular broken silhouette",
    },
    {
        "name": "cliff_outcrop_a", "height": 2.8,
        "subject": "a mossy granite cliff outcrop, rugged weathered rock formation with stepped natural ledges, "
                   "rounded eroded boulders and grass tufts on top, ragged natural outline",
    },
    {
        "name": "cliff_arch_a", "height": 5.0,
        "subject": "a natural sandstone rock arch, eroded weathered stone bridge formation with irregular organic "
                   "curves, undercut sides and moss patches, flowing wind-eroded silhouette",
    },
    {
        "name": "cliff_ledge_a", "height": 3.5,
        "subject": "a rugged rocky cliff ledge promontory, weathered limestone outcrop with a grassy top, "
                   "overhanging lip and steep broken rocky sides, irregular natural profile",
    },
    {
        "name": "cliff_boulder_cluster_a", "height": 2.4,
        "subject": "a natural cluster of large weathered coastal cliff boulders, rough fractured stone with rounded "
                   "eroded edges, moss patches and wet dark bases, organic clustered outline",
    },
    {
        "name": "cliff_shore_headland_a", "height": 8.0,
        "subject": "a tall dramatic coastal sea-cliff headland, a steep vertical wall of layered mid-grey and ochre "
                   "slate and basalt strata rising far above its narrow base, slanted wave-eroded ledges, a deep "
                   "wave-cut notch and undercut base, jagged iron-stained ridges, wet glistening tide-line rock, "
                   "barnacle and mussel clusters, dark kelp draped on the lower ledges, green moss and orange lichen "
                   "on the upper faces, salt-crusted crevices, tall broken cliff silhouette",
    },
    {
        "name": "cliff_shore_low_shelf_a", "height": 2.2,
        "subject": "a low coastal rocky shore shelf, sea-worn mid-grey basalt ledges with shallow tide pools, "
                   "rounded water-sculpted steps, wet algae-slick rock, barnacle and limpet encrusted rims, small "
                   "stranded kelp, pools reflecting the light, flowing organic contours",
    },
    {
        "name": "cliff_shore_tide_pool_a", "height": 1.8,
        "subject": "a coastal tide-pool rock formation, weathered mid-grey intertidal rock bowl with shallow pooled "
                   "ledges, rounded eroded hollows, wet green seaweed, mussel beds and barnacle crusts, sea-worn "
                   "organic shape",
    },
    {
        "name": "cliff_valley_gorge_a", "height": 7.0,
        "subject": "a tall steep rocky gorge cliff spur from a mountain valley, a towering wall of layered grey "
                   "sandstone and shale with tapered buttresses, carved water-worn channels, talus ledges, green moss "
                   "and fern patches in the cracks, sunlit pale rock faces, winding vertical cliff silhouette",
    },
    {
        "name": "cliff_valley_slope_b", "height": 4.5,
        "subject": "a terraced valley slope rock outcrop, weathered pale granite and lichen-covered stone ribs "
                   "emerging from a mossy bank, rounded eroded shoulders, shallow gullies, grass tufts and heather in "
                   "the crevices, soft flowing outline",
    },
    {
        "name": "cliff_outcrop_granite_b", "height": 3.0,
        "subject": "a fractured granite rock outcrop, blocky weathered granite tors with rounded joints and "
                   "exfoliation plates, lichen and moss stains, small ledges and natural stepped faces, ragged outline",
    },
    {
        "name": "cliff_outcrop_c", "height": 2.6,
        "subject": "a weathered limestone rock outcrop with karst fluting, rounded dissolved channels, broken "
                   "angular ledges, dark moss and fern tufts in the damp cracks, organic eroded form",
    },
    {
        "name": "seabed_reef_a", "height": 2.0, "seabed": True,
        "subject": "a low jagged seabed rock reef formation, broken layered grey rock with deep crevices, "
                   "overhangs and worn holes, encrusted with blue mussels, white barnacles, limpets and pink "
                   "coralline algae, brown kelp holdfasts with long dark olive kelp fronds draped over the rock, "
                   "scattered pebbles and shell fragments at the base, glistening wet rock, irregular broken outline",
    },
    {
        "name": "seabed_boulder_cluster_a", "height": 1.6, "seabed": True,
        "subject": "a single large water-worn seabed boulder with a flattened irregular angular shape, "
                   "encrusted with white barnacles, blue mussels, limpets and fine seaweed strands, patches of "
                   "pale sand and small pebbles at its base, wet glistening stone, organic natural shape",
    },
]


# --------------------------------------------------------------------------- tools / survival crafting

TOOLS = [
    {
        "name": "tool_rake_wood", "noun": "wooden hay rake", "height": 1.55, "flipVertical": False,
        "displayName": "Wooden hay rake",
        "subject": "a medieval wooden hay rake standing upright with the head at the top, long straight ashwood "
                   "handle, pegged wooden head bar with nine curved wooden tines, hemp binding, worn hand-polished "
                   "wood, full length visible, straight-on front view",
    },
    {
        "name": "tool_scythe", "noun": "scythe", "height": 1.65, "flipVertical": False,
        "displayName": "Scythe",
        "subject": "a medieval scythe standing upright, tall curved ashwood snath handle with two short hand grips, "
                   "long curved forged steel blade sweeping to the side, iron ring fittings and wooden wedge, full "
                   "length visible, straight-on front view",
    },
    {
        "name": "tool_pickaxe", "noun": "pickaxe", "height": 0.95, "flipVertical": False,
        "displayName": "Iron pickaxe",
        "subject": "a medieval iron pickaxe standing upright with the head at the top, wooden shaft, forged iron "
                   "double-pointed pick head with a central eye, worn wood and dark forged iron, full length visible, "
                   "straight-on front view",
    },
    {
        "name": "tool_wood_axe", "noun": "wood axe", "height": 0.80, "flipVertical": False,
        "displayName": "Wood axe",
        "subject": "a medieval wood axe standing upright with the head at the top, curved ashwood hatchet handle, "
                   "forged iron bearded axe head with a worn cutting edge, full length visible, straight-on front view",
    },
    {
        "name": "tool_blacksmith_anvil", "noun": "blacksmith anvil", "height": 0.36, "flipVertical": False,
        "displayName": "Blacksmith anvil",
        "subject": "a heavy forged iron blacksmith anvil with a flat polished face, one tapered horn, a hardy hole "
                   "and a stepped heel, set on a wide waisted base, hammer-marked dark iron, three-quarter front view",
    },
    {
        "name": "tool_blacksmith_forge", "noun": "blacksmith forge", "height": 1.55, "flipVertical": False,
        "displayName": "Blacksmith forge oven",
        "subject": "a medieval blacksmith forge oven, stone and rough brick hearth with a cast iron fire pot of "
                   "glowing orange coals, tall smoke hood and chimney, iron tools hung on the side, soot and heat "
                   "stains, three-quarter front view",
    },
    {
        "name": "tool_cooking_pot", "noun": "cast iron cooking cauldron", "height": 0.34, "flipVertical": False,
        "displayName": "Cast iron cooking pot",
        "subject": "a medieval cast iron cooking cauldron with a rounded soot-blackened body, three short tripod "
                   "feet, a curled bail handle with an iron hanger hook, rough cast iron texture, three-quarter front view",
    },
]

# --------------------------------------------------------------------------- shoreline stones

SHORE_STONES = [
    {
        "name": "stones_shore_granite_a", "height": 1.1,
        "subject": "a natural cluster of wet shoreline stones, rounded water-worn grey granite cobbles and larger "
                   "beach stones of varied sizes nestled together, green algae slick on the lower stones, barnacle "
                   "crusts and salt rims, glistening wet rock, organic clustered outline",
    },
    {
        "name": "stones_shore_slate_b", "height": 0.9,
        "subject": "a natural scatter of angular coastal shingle stones, flat layered dark slate and flint slabs "
                   "of varied sizes overlapping, wet dark grey surfaces with pale salt streaks, orange lichen flecks "
                   "and strands of dark kelp, glistening wet rock, organic layered outline",
    },
]

# --------------------------------------------------------------------------- canyon cliffs (vertical ridges)

CANYON_CLIFFS = [
    {
        "name": "cliff_canyon_gray_a", "height": 18.0,
        "subject": "a towering canyon cliff wall of pale grey limestone and sandstone, strong vertical fluted "
                   "ridges and column buttresses like a canyon wall, deep vertical cracks, eroded alcoves and "
                   "overhangs, stepped broken ledges, talus blocks at the base, ragged top crest, the whole wall "
                   "visible with grey background around it",
    },
    {
        "name": "cliff_canyon_brown_b", "height": 16.0,
        "subject": "a towering canyon cliff wall of warm brown and red layered sandstone, strong vertical fluted "
                   "ridges and column buttresses like a canyon wall, dark desert-varnish streaks down the faces, "
                   "weathered alcoves and broken ledges, fallen boulders at the base, ragged top crest, the whole "
                   "wall visible with grey background around it",
    },
    {
        "name": "cliff_canyon_gray_c", "height": 14.0,
        "subject": "a freestanding grey and buff canyon escarpment chunk with vertical ridged rock columns and "
                   "tapered flutes, layered strata, narrow eroded gullies between the columns, broken ledges with "
                   "rubble at the base, ragged top crest, the whole formation visible with grey background around it",
    },
]

# --------------------------------------------------------------------------- wardrobes (8 medieval outfit sets)

WARDROBES = [
    {"name": "wardrobe_01_wool_tunic", "label": "wool tunic", "height": 0.85,
     "subject": "a medieval peasant's coarse brown wool tunic with a laced collar, long sleeves, belted waist and "
                "short skirt, hand-spun wool cloth texture with repair patches"},
    {"name": "wardrobe_02_linen_shirt", "label": "linen shirt", "height": 0.80,
     "subject": "a medieval undyed linen shirt with a wide neck, long sleeves and leather lacing, natural flax "
                "cloth weave and soft folds"},
    {"name": "wardrobe_03_leather_jerkin", "label": "leather jerkin", "height": 0.75,
     "subject": "a medieval dark oiled leather jerkin with laced front, standing collar and quilted shoulders, "
                "worn stitching and brass studs"},
    {"name": "wardrobe_04_tan_leather", "label": "tan leather doublet", "height": 0.80,
     "subject": "a medieval tan tanned-leather doublet with shoulder straps, stitched seams, rough suede panels "
                "and brass buckles"},
    {"name": "wardrobe_05_traveler_cloak", "label": "hooded travelling cloak", "height": 0.95,
     "subject": "a medieval hooded wool travelling cloak in dark green with a round brass clasp, long draped "
                "folds, coarse wool weave and a hood"},
    {"name": "wardrobe_06_merchant_coat", "label": "merchant wool coat", "height": 0.90,
     "subject": "a medieval merchant's long wool coat in deep blue with a fur-trimmed collar, gold-thread "
                "buttons, lined sleeves and a fitted waist"},
    {"name": "wardrobe_07_noble_doublet", "label": "noble doublet", "height": 0.85,
     "subject": "a medieval nobleman's velvet doublet in crimson with gold embroidery, slashed puffed sleeves, "
                "stiff collar and gilt buttons, rich velvet sheen"},
    {"name": "wardrobe_08_noble_gown", "label": "noble gown", "height": 1.05,
     "subject": "a medieval noblewoman's deep green velvet gown with gold-embroidered neckline, long flowing "
                "sleeves, fitted bodice and full pleated skirt, rich velvet folds"},
    {"name": "wardrobe_09_apron_blacksmith", "label": "blacksmith apron", "height": 0.95,
     "subject": "a medieval blacksmith's heavy leather apron with a bib chest panel, neck strap, crossed back "
                "straps, a large front pocket, soot-stained scored hide with burn marks, sleeveless garment shell"},
]

# --------------------------------------------------------------------------- characters

CHARACTERS = [
    {
        "name": "char_knight_male_base", "noun": "knight character figure", "height": 1.80,
        "displayName": "Knight male base body (nude)",
        "subject": "a full-body photorealistic anatomical character reference of an athletic medieval knight man, "
                   "standing upright in a relaxed T-pose facing the camera, bare unclothed body, detailed face with "
                   "short hair and light stubble, defined muscles, detailed hands arms and legs, bare feet, "
                   "classical anatomical study, full figure head to toe in frame",
    },
    {
        "name": "char_knight_female_base", "noun": "knight character figure", "height": 1.72,
        "displayName": "Knight female base body (nude)",
        "subject": "a full-body photorealistic anatomical character reference of an athletic medieval knight woman, "
                   "standing upright in a relaxed T-pose facing the camera, bare unclothed body, detailed face with "
                   "braided hair, defined muscles, detailed hands arms and legs, bare feet, classical anatomical "
                   "study, full figure head to toe in frame",
    },
    {
        "name": "char_knight_full_bright_steel", "noun": "armoured knight", "height": 1.85,
        "displayName": "Knight in full Bright Steel armour",
        "subject": "a full-body photorealistic medieval knight wearing a complete suit of bright polished silver "
                   "steel plate armour with raised gold heraldic ornaments and filigree, great helm with a raised "
                   "gold crest, breastplate, layered pauldrons, gauntlets, leg harness and sabatons, standing "
                   "upright facing the camera, full figure head to toe in frame",
    },
]

# --------------------------------------------------------------------------- ranged gear

RANGED = [
    {
        "name": "weapon_longbow_yew", "noun": "english longbow", "height": 1.80, "supportTag": "weapon",
        "displayName": "Yew longbow",
        "subject": "a traditional medieval english yew longbow, one tall gently curved wooden stave about six feet "
                   "long with a D-shaped cross-section, pale cream sapwood on the bow back and dark brown heartwood "
                   "on the belly, two carved polished horn nocks at the tips, a taut waxed linen bowstring attached, "
                   "a stitched dark leather grip wrapped at the centre, the bow standing perfectly vertical, full "
                   "length visible, straight-on front view, museum catalog photograph",
    },
    {
        "name": "weapon_crossbow_steel", "noun": "steel-prod crossbow", "height": 0.75, "supportTag": "weapon",
        "displayName": "Medieval crossbow",
        "subject": "a medieval steel-prod crossbow arbalest shown in side profile, polished dark walnut wooden tiller "
                   "stock with a curved shoulder butt, an iron trigger lever underneath, a thick tapering steel bow "
                   "prod bound to the stock by a forged iron collar and cord binding, a steel foot stirrup at the "
                   "muzzle, a taut twisted bowstring held by the steel nut, leather-wrapped grip, full length "
                   "visible, side view, museum catalog photograph",
    },
    {
        "name": "quiver_leather_medieval", "noun": "leather quiver", "height": 0.55, "supportTag": "quiver",
        "displayName": "Leather quiver",
        "subject": "a medieval stitched brown leather arrow quiver with a stiff rim, tooled decorative band, riveted "
                   "seams and a shoulder strap, holding a bundle of grey-goose feathered arrows with bodkin heads "
                   "sticking out of the top, worn leather grain, straight-on front view",
    },
    {
        "name": "ammo_arrows_medieval", "noun": "arrow bundle", "height": 0.75, "supportTag": "ammo",
        "displayName": "Medieval arrows",
        "subject": "a neat bundle of three medieval war arrows bound with cord, straight ash shafts, grey goose "
                   "feather fletching and forged bodkin steel heads, straight-on front view",
    },
]

# --------------------------------------------------------------------------- builders

def _assemble_armor(style_key, slot):
    st = STYLES[style_key]
    piece = ARMOR_PIECES[slot]
    subject = piece["subject"].format(era=st["era"])
    return (
        f"{FRAME_ARMOR.format(noun=piece['noun'])}, {subject}, "
        f"full plate armour in {st['material']}, {st['motif']} across the plates, {st['trim']}, "
        f"{piece['only']}, {METAL_DETAIL_ARMOR}, {TAIL_ARMOR}"
    )


def _assemble_weapon(job):
    st = STYLES[job["style"]]
    subject = job["subject"].format(era=st["era"])
    return (
        f"{FRAME_ARMOR.format(noun=job['noun'])}, {subject}, "
        f"forged from {st['material']}, {st['motif']} {job['placement']}, {st['trimMetal']}, "
        f"{job['only']}, {METAL_DETAIL_WEAPON}, {TAIL_ARMOR}"
    )


def _assemble_shield(job):
    st = STYLES[job["style"]]
    subject = job["subject"].format(era=st["era"])
    return (
        f"{FRAME_ARMOR.format(noun=job['noun'])}, {subject}, "
        f"made of {st['material']}, {st['motif']} {job['placement']}, {st['trimMetal']}, "
        f"riveted steel rim, {job['only']}, {METAL_DETAIL_WEAPON}, {TAIL_ARMOR}"
    )


def _assemble_cliff(job):
    if job.get("seabed"):
        return f"{FRAME_SEABED}, {job['subject']}, {ROCK_DETAIL}, {TAIL_CLIFF}", SEABED_NEG
    if job.get("wall"):
        # same bounded-object framing that produced the valley gorge chunk; a
        # different "from below" camera made SD3.5 fill the frame with rock texture.
        return f"{FRAME_CLIFF}, {job['subject']}, the entire formation visible with clear edges, {ROCK_DETAIL}, {TAIL_CLIFF}", CLIFF_NEG
    return f"{FRAME_CLIFF}, {job['subject']}, {ROCK_DETAIL}, {TAIL_CLIFF}", CLIFF_NEG


def build_jobs(hd=False, pipeline_type="1024_cascade", texture=4096, decimation=1000000, steps=12):
    """Full job list for TRELLIS.2.

    4 armour sets x 8 slots (incl. bright polished steel + gold details),
    5 bright-steel helmet variants (bascinet, armet, sallet, barbute, kettle
    hat), 8 weapons, 4 shields, 15 rock/coast/valley/outcrop/seabed scans and
    4 large cliff-wall formations (10-15 m). Default pipeline_type is the safe
    1024_cascade on a 16 GB card; 1536_cascade is opt-in per run.
    """
    jobs = []
    order = 1
    for si, style_key in enumerate(("gilded_cross", "black_sun", "royal_lion", "bright_steel", "plain_steel"), start=1):
        st = STYLES[style_key]
        group = f"0{si}_armor_set_{style_key}"
        for slot in ARMOR_ORDER:
            piece = ARMOR_PIECES[slot]
            name = f"armor_{style_key}_{piece['name']}"
            jobs.append({
                "order": order,
                "name": name,
                "group": group,
                "kind": "armor",
                "slot": slot,
                "style": "armor",
                "styleKey": style_key,
                "styleName": st["styleName"],
                "prompt": _assemble_armor(style_key, slot),
                "negative": NEG_ARMOR + (", " + piece["neg"] if piece.get("neg") else ""),
                "height": piece["height"],
                "seed": 1,
                "texture": texture,
                "pipeline_type": pipeline_type,
                "decimation": decimation,
                "steps": steps,
                "equip": {
                    "character": "knight_templar",
                    "partCategory": "armor",
                    "equipSlot": slot,
                    "itemId": name,
                    "displayName": f"{st['styleName'].split(' - ')[0]} {piece['label']}",
                    "defaultEquipped": False,
                },
            })
            order += 1

    # Extra period helmet forms in the bright polished steel + gold style.
    st = STYLES["bright_steel"]
    for hv in HELM_VARIANTS:
        name = f"armor_bright_steel_helm_{hv['name']}"
        subject = hv["subject"].format(era=st["era"])
        prompt = (
            f"{FRAME_ARMOR.format(noun=hv['label'] + ' helmet')}, {subject}, "
            f"full plate armour in {st['material']}, {st['motif']} across the plates, {st['trim']}, "
            f"{hv['only']}, {METAL_DETAIL_ARMOR}, {TAIL_ARMOR}"
        )
        jobs.append({
            "order": order,
            "name": name,
            "group": "04_armor_set_bright_steel_helms",
            "kind": "armor",
            "slot": "head",
            "style": "armor",
            "styleKey": "bright_steel",
            "styleName": st["styleName"],
            "prompt": prompt,
            "negative": NEG_ARMOR + ", " + hv["neg"],
            "height": 0.36,
            "seed": 1,
            "texture": texture,
            "pipeline_type": pipeline_type,
            "decimation": decimation,
            "steps": steps,
            "equip": {
                "character": "knight_templar",
                "partCategory": "armor",
                "equipSlot": "head",
                "itemId": name,
                "displayName": f"Bright Steel {hv['label']}",
                "defaultEquipped": False,
            },
        })
        order += 1

    for w in WEAPONS:
        st = STYLES[w["style"]]
        jobs.append({
            "order": order,
            "name": w["name"],
            "group": "05_weapons",
            "kind": "weapon",
            "slot": "weapon",
            "style": "armor",
            "styleKey": w["style"],
            "styleName": st["styleName"],
            "prompt": _assemble_weapon(w),
            "negative": NEG_ARMOR + WEAPON_NEG_EXTRA,
            "height": w["height"],
            "seed": 1,
            "flipVertical": bool(w.get("flipVertical", False)),
            "texture": texture,
            "pipeline_type": pipeline_type,
            "decimation": decimation,
            "steps": steps,
            "equip": {
                "itemId": w["itemId"],
                "displayName": w["displayName"],
                "supportTag": "weapon",
            },
        })
        order += 1

    for sh in SHIELDS:
        st = STYLES[sh["style"]]
        jobs.append({
            "order": order,
            "name": sh["name"],
            "group": "06_shields",
            "kind": "shield",
            "slot": "shield",
            "style": "armor",
            "styleKey": sh["style"],
            "styleName": st["styleName"],
            "prompt": _assemble_shield(sh),
            "negative": NEG_ARMOR + SHIELD_NEG_EXTRA,
            "height": sh["height"],
            "seed": 1,
            "texture": texture,
            "pipeline_type": pipeline_type,
            "decimation": decimation,
            "steps": steps,
            "equip": {
                "itemId": sh["itemId"],
                "displayName": sh["displayName"],
                "supportTag": "shield",
            },
        })
        order += 1

    for c in list(CLIFFS) + [{**w, "wall": True} for w in CLIFF_WALLS]:
        prompt, neg = _assemble_cliff(c)
        jobs.append({
            "order": order,
            "name": c["name"],
            "group": "07_cliffs",
            "kind": "seabed" if c.get("seabed") else "cliff",
            "slot": "cliff",
            "style": "cliff",
            "styleName": "Photoreal coastline / valley / seabed / cliff wall scan",
            "prompt": prompt,
            "negative": neg,
            "height": c["height"],
            "seed": 1,
            "texture": texture,
            "pipeline_type": pipeline_type,
            "decimation": decimation,
            "steps": steps,
            "remesh": False,
            "supportTag": "terrain_seabed" if c.get("seabed") else "terrain_cliff",
        })
        order += 1

    # ---- tools / survival crafting props
    for t in TOOLS:
        prompt = (
            f"{FRAME_ARMOR.format(noun=t['noun'])}, {t['subject']}, forged iron and seasoned wood, "
            f"battle-worn micro-scratches and edge wear, tarnish in the recesses, "
            f"only the {t['noun']} alone, no hand, no stand, no extra objects, {TAIL_ARMOR}"
        )
        jobs.append({
            "order": order, "name": t["name"], "group": "08_tools", "kind": "tool", "slot": "tool",
            "style": "tool", "styleName": "Survival crafting / farming tool, photorealistic",
            "prompt": prompt, "negative": NEG_ARMOR + WEAPON_NEG_EXTRA,
            "height": t["height"], "seed": 1, "flipVertical": bool(t.get("flipVertical", False)),
            "texture": texture, "pipeline_type": pipeline_type, "decimation": decimation, "steps": steps,
            "equip": {"itemId": t["name"], "displayName": t["displayName"], "supportTag": "tool"},
        })
        order += 1

    # ---- shoreline stones (2 photoreal styles)
    for s in SHORE_STONES:
        jobs.append({
            "order": order, "name": s["name"], "group": "09_shore_stones", "kind": "cliff", "slot": "cliff",
            "style": "cliff", "styleName": "Photoreal shoreline stones",
            "prompt": f"{FRAME_CLIFF}, {s['subject']}, {ROCK_DETAIL}, {TAIL_CLIFF}", "negative": CLIFF_NEG,
            "height": s["height"], "seed": 1, "texture": texture, "pipeline_type": pipeline_type,
            "decimation": decimation, "steps": steps, "remesh": False, "supportTag": "terrain_rock",
        })
        order += 1

    # ---- canyon cliffs with vertical ridges (gray + brown variations)
    for c in CANYON_CLIFFS:
        prompt, neg = _assemble_cliff({**c, "wall": True})
        jobs.append({
            "order": order, "name": c["name"], "group": "10_canyon_cliffs", "kind": "cliff", "slot": "cliff",
            "style": "cliff", "styleName": "Photoreal canyon cliff wall (vertical ridges)",
            "prompt": prompt, "negative": neg,
            "height": c["height"], "seed": 1, "texture": texture, "pipeline_type": pipeline_type,
            "decimation": decimation, "steps": steps, "remesh": False, "supportTag": "terrain_cliff",
        })
        order += 1

    # ---- 8 medieval wardrobe sets (ghost-mannequin garment photography)
    for wset in WARDROBES:
        name = wset["name"]
        prompt = (
            f"{FRAME_ARMOR.format(noun=wset['label'])}, an empty medieval {wset['subject']}, displayed as if worn on "
            f"an invisible ghost mannequin with the volume of a body beneath, no visible body, no head, no hands, "
            f"no mannequin stand, crisp cloth weave, stitched seams, natural folds and soft shadow, {TAIL_ARMOR}"
        )
        jobs.append({
            "order": order, "name": name, "group": "11_wardrobes", "kind": "wardrobe", "slot": "chest",
            "style": "cloth", "styleName": "Medieval wardrobe set",
            "prompt": prompt, "negative": NEG_ARMOR + ", skin, head, hands, face",
            "height": wset["height"], "seed": 1, "texture": texture, "pipeline_type": pipeline_type,
            "decimation": decimation, "steps": steps,
            "equip": {"character": "knight_templar", "partCategory": "wardrobe", "equipSlot": "chest",
                      "itemId": name, "displayName": wset["label"].title()},
        })
        order += 1

    # ---- characters: knight male/female base bodies + full armoured knight
    for ch in CHARACTERS:
        prompt = (
            f"isolated studio character photograph of a single {ch['noun']}, centred and complete in frame with "
            f"even margins, plain seamless light-grey studio background, soft even lighting, no props, no text, "
            f"no stand, {ch['subject']}, {TAIL_ARMOR}"
        )
        jobs.append({
            "order": order, "name": ch["name"], "group": "12_characters", "kind": "character", "slot": "character",
            "style": "character", "styleName": "Photoreal medieval character figure",
            "prompt": prompt, "negative": NEG_CHARACTER_BASE if "_base" in ch["name"] else NEG_CHARACTER_ARMED,
            "height": ch["height"], "seed": 1, "texture": texture, "pipeline_type": pipeline_type,
            "decimation": decimation, "steps": steps, "supportTag": "character",
            "equip": {"displayName": ch["displayName"]},
        })
        order += 1

    # ---- ranged gear: longbow, crossbow, leather quiver, arrows
    for r in RANGED:
        prompt = (
            f"{FRAME_ARMOR.format(noun=r['noun'])}, {r['subject']}, seasoned wood, forged steel, waxed cord and "
            f"worn leather, battle-worn micro-scratches and edge wear, only the {r['noun']} alone, no hand, no stand, "
            f"no extra objects, {TAIL_ARMOR}"
        )
        jobs.append({
            "order": order, "name": r["name"], "group": "13_ranged", "kind": "weapon", "slot": "weapon",
            "style": "tool", "styleName": "Medieval ranged gear, photorealistic",
            "prompt": prompt, "negative": NEG_ARMOR + WEAPON_NEG_EXTRA,
            "height": r["height"], "seed": 1, "flipVertical": False,
            "texture": texture, "pipeline_type": pipeline_type, "decimation": decimation, "steps": steps,
            "equip": {"itemId": r["name"], "displayName": r["displayName"], "supportTag": r["supportTag"]},
            "supportTag": r["supportTag"],
        })
        order += 1

    if hd:
        for j in jobs:
            j["steps"] = 16
            j["texture"] = 4096
            j["pipeline_type"] = "1024_cascade"
    return jobs
