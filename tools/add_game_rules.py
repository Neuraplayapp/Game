#!/usr/bin/env python3
"""Adds the trades, foods, animals, boxes and knacks to a game.json, by id. What is there and not
named here stays as it is; running it twice changes nothing.   python tools/add_game_rules.py [game.json]"""
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

ITEMS = [
    # what things need from the one who holds them, and how well they do their work
    dict(id='pickaxe', label='Stone pickaxe', power=1.0, skill='mining', level=1),
    dict(id='axe', label='Stone axe', power=1.0, skill='woodcutting', level=1),
    dict(id='war_hammer', skill='mining', level=10, power=1.15),
    dict(id='iron_pickaxe', label='Iron pickaxe', use='tool:pickaxe', group='tools', icon='picke', power=1.4, skill='mining', level=8,
         about='Bites into stone that only chips under the old one.'),
    dict(id='iron_axe', label='Iron axe', use='tool:axe', group='tools', icon='wooden_axe', power=1.4, skill='woodcutting', level=8, about='Keeps its edge past the first tree.'),
    dict(id='steel_pickaxe', label='Steel pickaxe', use='tool:pickaxe', group='tools', icon='picke', power=1.9, skill='mining', level=22, about='For walls that were built to last.'),
    dict(id='steel_axe', label='Steel axe', use='tool:axe', group='tools', icon='wooden_axe', power=1.9, skill='woodcutting', level=22, about='Two men used to do this.'),
    # arms: the first of the named models that is installed is used, in the hand and on the arm
    dict(id='longsword', label='Longsword', use='weapon', group='arms', icon='longsword', about='One hand, two edges you should mind.', kind='blade', length=1.08, damage=27, models=['weapon_gilded_cross_longsword', 'longsword', 'sword'], skill='blades', level=6),
    dict(id='round_shield', label='Round shield', use='shield', group='arms', icon='round_shield', about='Hold right click to block.', length=0.72, models=['shield_royal_lion_round', 'round_shield_wood'], skill='defence', level=1),
    dict(id='dagger', label='Dagger', use='weapon', kind='blade', length=0.42, damage=16, group='arms', icon='weapon_royal_lion_dagger', models=['weapon_royal_lion_dagger', 'dagger'], about='Quick and quiet. Deadly from behind.', skill='blades', level=1),
    dict(id='battleaxe', label='Battleaxe', use='weapon', kind='hafted', length=0.95, damage=36, group='arms', icon='weapon_black_sun_battleaxe', models=['weapon_black_sun_battleaxe', 'battleaxe', 'wooden_axe'], about='Slow. It does not need to be fast.', skill='blades', level=15),
    dict(id='mace', label='Flanged mace', use='weapon', kind='hafted', length=0.75, damage=31, group='arms', icon='weapon_black_sun_flanged_mace', models=['weapon_black_sun_flanged_mace', 'mace', 'ornate_war_hammer'], about='Goes through a raised shield better than a blade.', skill='blades', level=10),
    dict(id='heater_shield', label='Heater shield', use='shield', length=0.86, group='arms', icon='shield_black_sun_heater', models=['shield_black_sun_heater', 'shield_gilded_cross_heater'], about='Covers more than a round one.', skill='defence', level=10),
    dict(id='kite_shield', label='Kite shield', use='shield', length=1.05, group='arms', icon='shield_gilded_cross_kite', models=['shield_gilded_cross_kite'], about='Shoulder to knee. Made for the saddle.', skill='defence', level=18),
    # materials
    dict(id='iron_ore', label='Iron ore', group='materials', about='Rust-red and heavy. Found in rock with a pickaxe.'),
    dict(id='charcoal', label='Charcoal', group='materials', about='Wood burned slowly. Hot enough for iron.'),
    dict(id='iron_scrap', label='Iron bar', about='Smelted at a fire pit, or taken from iron things.'),
    dict(id='steel_bar', label='Steel bar', group='materials', about='Iron, charcoal and patience.'),
    dict(id='hide', label='Hide', group='materials', about='Tan it over a fire to make leather.'),
    dict(id='leather', label='Leather', group='materials', about='For grips, straps and bellows.'),
    dict(id='feather', label='Feathers', group='materials', about='Soft. Somebody misses them.'),
    dict(id='wool', label='Wool', group='materials', about='Warm, and it grows back.'),
    dict(id='burnt_food', label='Burnt food', group='food', about='It was food once.'),
    dict(id='wheat', use='feed', group='food', about='Bread, or a way to a deer\'s heart.'),
    dict(id='herbs', use='food', group='food', heal=4, stamina=10, about='Bitter, and good for you. Deer like it too.'),
    # food
    dict(id='bread', label='Bread', use='food', group='food', heal=18, stamina=25, about='Still warm, if you hurry.'),
    dict(id='venison_raw', label='Raw venison', use='', group='food', about='Cook it at a fire.'),
    dict(id='venison', label='Roast venison', use='food', group='food', heal=45, stamina=40, about='Worth the walk.'),
    dict(id='chicken_raw', label='Raw chicken', use='', group='food', about='Cook it at a fire.'),
    dict(id='roast_chicken', label='Roast chicken', use='food', group='food', heal=28, stamina=25, about='Crisp on the outside.'),
    dict(id='meat_raw', label='Raw meat', use='', group='food', about='Cook it at a fire.'),
    dict(id='roast_meat', label='Roast meat', use='food', group='food', heal=38, stamina=35, about='Nobody asks for seconds twice.'),
    dict(id='egg', label='Egg', use='', group='food', about='Fry it.'),
    dict(id='fried_egg', label='Fried egg', use='food', group='food', heal=14, stamina=15, about='Sunny side up.'),
    dict(id='milk', label='Milk', use='food', group='food', heal=10, stamina=30, about='Straight from the source.'),
    dict(id='herb_broth', label='Herb broth', use='food', group='food', heal=22, stamina=45, about='Smells like a forest after rain.'),
    dict(id='hunters_stew', label="Hunter's stew", use='food', group='food', heal=80, stamina=80, about='Venison, herbs and barley-water. Puts you back on your feet.'),
    dict(id='storage_chest', about='Open it with E. What you put in stays in.'),
    dict(id='crate', about='Holds a little. Stacks well.'), dict(id='barrel', about='Holds a little. Rolls when pushed.'),
    dict(id='camp_fire', about='Cook, smelt and forge here.'),
    dict(id='straw_bed', about='Sleep as long as you like. The crops grow meanwhile.'),
    dict(id='fence', about='Four sides of it and a gate make a pen.'),
]

FIRE = 'fire_pit'
RECIPES = [
    dict(makes='wood_stick', needs={'wood_scrap': 1}, count=2, level=1, xp=2, seconds=0.8),
    dict(makes='pickaxe', needs={'stone_rubble': 3, 'wood_stick': 2}, level=1, xp=6), dict(makes='axe', needs={'stone_rubble': 2, 'wood_stick': 1}, level=1, xp=6),
    dict(makes='spade', needs={'stone_rubble': 1, 'wood_stick': 2}, level=2, xp=6), dict(makes='hoe', needs={'stone_rubble': 1, 'wood_stick': 2}, level=2, xp=6),
    dict(makes='war_hammer', needs={'stone_rubble': 6, 'wood_stick': 1, 'leather': 1}, level=10, xp=16, seconds=3),
    dict(makes='bucket', needs={'wood_scrap': 4}, level=2, xp=6), dict(makes='straw_bundle', needs={'plant_fibre': 3}, level=1, xp=2, seconds=0.9),
    dict(makes='straw_bed', needs={'wood_scrap': 6, 'straw_bundle': 3}, level=3, xp=10, seconds=2.5), dict(makes='camp_fire', needs={'stone_rubble': 6, 'wood_scrap': 3}, level=1, xp=8, seconds=2.5),
    dict(makes='stool', needs={'wood_scrap': 2}, level=1, xp=4), dict(makes='bench', needs={'wood_scrap': 4}, level=3, xp=7), dict(makes='table', needs={'wood_scrap': 6}, level=5, xp=10),
    dict(makes='shelf', needs={'wood_scrap': 5}, level=6, xp=10), dict(makes='crate', needs={'wood_scrap': 4}, level=4, xp=8),
    dict(makes='storage_chest', needs={'wood_scrap': 6, 'iron_scrap': 1}, level=6, xp=14, seconds=2.5), dict(makes='barrel', needs={'wood_scrap': 5, 'iron_scrap': 1}, level=9, xp=14, seconds=2.5),
    dict(makes='fence', needs={'wood_scrap': 3}, level=4, xp=6), dict(makes='fence_gate', needs={'wood_scrap': 4}, level=5, xp=8), dict(makes='signpost', needs={'wood_scrap': 3}, level=6, xp=7),
    dict(makes='stone_wall', needs={'stone_rubble': 6}, level=8, xp=10, seconds=2.5), dict(makes='door', needs={'wood_scrap': 6, 'iron_scrap': 1}, level=10, xp=16, seconds=2.5),
    dict(makes='lamp_post', needs={'wood_scrap': 2, 'iron_scrap': 2}, level=12, xp=18, seconds=2.5), dict(makes='shelter', needs={'wood_scrap': 20, 'straw_bundle': 8}, level=14, xp=45, seconds=6),
    dict(makes='stone_stairs', needs={'stone_rubble': 12}, level=15, xp=24, seconds=4), dict(makes='well', needs={'stone_rubble': 14, 'wood_scrap': 6}, level=16, xp=40, seconds=6),
    dict(makes='cart', needs={'wood_scrap': 14, 'iron_scrap': 2}, level=18, xp=45, seconds=6), dict(makes='pier', needs={'wood_scrap': 16}, level=20, xp=40, seconds=5),
    dict(makes='house', needs={'wood_scrap': 40, 'stone_rubble': 30, 'straw_bundle': 16, 'iron_scrap': 4}, level=28, xp=160, seconds=12),
    dict(makes='herb_seed', needs={'plant_fibre': 2}, skill='farming', level=1, xp=3),
    dict(makes='leather', needs={'hide': 1}, station=FIRE, level=4, xp=10, seconds=2.5),
    # smithing
    dict(makes='charcoal', needs={'wood_scrap': 2}, count=2, station=FIRE, skill='smithing', level=1, xp=3, seconds=1.4),
    dict(makes='iron_scrap', needs={'iron_ore': 2, 'charcoal': 1}, station=FIRE, skill='smithing', level=1, xp=8, seconds=2.4),
    dict(makes='steel_bar', needs={'iron_scrap': 2, 'charcoal': 2}, station=FIRE, skill='smithing', level=15, xp=20, seconds=3.4),
    dict(makes='round_shield', needs={'wood_scrap': 6, 'iron_scrap': 1}, station=FIRE, skill='smithing', level=3, xp=14, seconds=3),
    dict(makes='dagger', needs={'iron_scrap': 1, 'wood_stick': 1}, station=FIRE, skill='smithing', level=4, xp=14, seconds=3),
    dict(makes='iron_axe', needs={'iron_scrap': 2, 'wood_stick': 1}, station=FIRE, skill='smithing', level=6, xp=18, seconds=3.4),
    dict(makes='iron_pickaxe', needs={'iron_scrap': 3, 'wood_stick': 1}, station=FIRE, skill='smithing', level=7, xp=22, seconds=3.6),
    dict(makes='longsword', needs={'iron_scrap': 4, 'leather': 1, 'wood_stick': 1}, station=FIRE, skill='smithing', level=10, xp=34, seconds=5),
    dict(makes='heater_shield', needs={'wood_scrap': 6, 'iron_scrap': 3, 'leather': 1}, station=FIRE, skill='smithing', level=12, xp=34, seconds=4.5),
    dict(makes='mace', needs={'iron_scrap': 5, 'wood_stick': 1, 'leather': 1}, station=FIRE, skill='smithing', level=14, xp=40, seconds=5),
    dict(makes='steel_axe', needs={'steel_bar': 2, 'wood_stick': 1, 'leather': 1}, station=FIRE, skill='smithing', level=20, xp=60, seconds=6),
    dict(makes='battleaxe', needs={'steel_bar': 3, 'wood_stick': 2, 'leather': 1}, station=FIRE, skill='smithing', level=21, xp=70, seconds=6),
    dict(makes='steel_pickaxe', needs={'steel_bar': 3, 'wood_stick': 1, 'leather': 1}, station=FIRE, skill='smithing', level=22, xp=70, seconds=6),
    dict(makes='kite_shield', needs={'steel_bar': 2, 'wood_scrap': 8, 'leather': 2}, station=FIRE, skill='smithing', level=24, xp=75, seconds=6),
    # cooking
    dict(makes='fried_egg', needs={'egg': 1}, station=FIRE, skill='cooking', level=1, xp=5, seconds=1.4, burns='burnt_food'),
    dict(makes='roast_chicken', needs={'chicken_raw': 1}, station=FIRE, skill='cooking', level=1, xp=8, seconds=2.2, burns='burnt_food'),
    dict(makes='bread', needs={'wheat': 2}, station=FIRE, skill='cooking', level=3, xp=9, seconds=2.4, burns='burnt_food'),
    dict(makes='herb_broth', needs={'herbs': 3}, station=FIRE, skill='cooking', level=5, xp=12, seconds=2.4, burns='burnt_food'),
    dict(makes='roast_meat', needs={'meat_raw': 1}, station=FIRE, skill='cooking', level=6, xp=13, seconds=2.6, burns='burnt_food'),
    dict(makes='venison', needs={'venison_raw': 1}, station=FIRE, skill='cooking', level=7, xp=16, seconds=2.8, burns='burnt_food'),
    dict(makes='hunters_stew', needs={'venison_raw': 1, 'herbs': 2, 'wheat': 1}, station=FIRE, skill='cooking', level=14, xp=34, seconds=4, burns='burnt_food'),
]


def find(item, chance, least=1, most=None):
    return dict(item=item, chance=chance, least=least, most=most or least)


CONTAINERS = [
    dict(match=['chest'], label='Chest', slots=24, loot=[find('bread', .55, 1, 2), find('iron_scrap', .5, 1, 3), find('charcoal', .4, 2, 5), find('leather', .3), find('herbs', .45, 1, 4),
                                                         find('wheat_seed', .45, 2, 6), find('dagger', .10), find('steel_bar', .08)]),
    dict(match=['barrel'], label='Barrel', slots=10, loot=[find('wheat', .5, 2, 6), find('herbs', .35, 1, 3), find('bread', .2), find('charcoal', .2, 2, 4)]),
    dict(match=['crate'], label='Crate', slots=12, loot=[find('wood_scrap', .55, 2, 6), find('plant_fibre', .4, 2, 5), find('hide', .2), find('iron_ore', .25, 1, 3), find('feather', .2, 2, 6)]),
    dict(match=['cupboard', 'cabinet', 'wardrobe', 'drawer', 'shelf01', 'sack'], label='Shelf', slots=14, loot=[find('bread', .4), find('herbs', .4, 1, 3), find('wheat', .3, 1, 4)]),
    dict(match=['body:bandit'], label='Bandit', slots=12, loot=[find('iron_scrap', .55, 1, 2), find('bread', .5), find('dagger', .35), find('longsword', .15), find('leather', .3), find('herbs', .4, 1, 2)]),
    dict(match=['body:guard'], label='Guard', slots=12, loot=[find('bread', .6), find('iron_scrap', .5, 1, 3), find('round_shield', .25), find('longsword', .25)]),
    dict(match=['body:'], label='Villager', slots=12, loot=[find('wheat', .6, 1, 3), find('bread', .4), find('herbs', .3)]),
]

GATES = [
    dict(match='hemlock_forest', skill='woodcutting', level=8), dict(match='hemlock_field', skill='woodcutting', level=3), dict(match='jacaranda', skill='woodcutting', level=10),
    dict(match='castle', skill='mining', level=30), dict(match='cathedral', skill='mining', level=30), dict(match='palace', skill='mining', level=30),
    dict(match='fort_wall', skill='mining', level=25), dict(match='fort_tower', skill='mining', level=25), dict(match='fort_gate', skill='mining', level=25),
    dict(match='great_hall', skill='mining', level=22), dict(match='gothic_library', skill='mining', level=22), dict(match='mh_house', skill='mining', level=12),
    dict(match='cliff_', skill='mining', level=12),
]

VEINS = [dict(item='iron_ore', level=1, chance=0.13, xp=4), dict(item='iron_ore', level=12, chance=0.10, xp=6)]

ANIMALS = [
    dict(id='chicken', label='Hen', models=['chicken', 'rooster'], health=10, walk=0.55, run=3.4, shy=2.2, width=0.18, food=['wheat_seed', 'wheat'], feeds=3, level=1, xp=8,
         loot=[find('chicken_raw', 1), find('feather', 1, 1, 4)], gives='egg', givesEvery=240),
    dict(id='deer', label='Deer', models=['deer'], health=55, walk=1.1, run=8.5, shy=13, width=0.45, food=['wheat', 'herbs'], feeds=6, level=8, xp=24,
         loot=[find('venison_raw', 1, 2, 4), find('hide', 1, 1, 2)]),
    dict(id='sheep', label='Sheep', models=['sheep', 'lamb'], health=40, walk=0.9, run=5, shy=5, width=0.4, food=['wheat', 'herbs'], feeds=4, level=3, xp=14,
         loot=[find('meat_raw', 1, 1, 3), find('wool', 1, 1, 2)], gives='wool', givesEvery=420),
    dict(id='cow', label='Cow', models=['cow', 'cattle', 'bull'], health=90, walk=0.9, run=5, shy=4, width=0.7, food=['wheat'], feeds=5, level=6, xp=20,
         loot=[find('meat_raw', 1, 3, 6), find('hide', 1, 1, 2)], gives='milk', givesEvery=300),
    dict(id='pig', label='Pig', models=['pig', 'boar'], health=50, walk=0.8, run=6, shy=5, width=0.4, food=['wheat', 'herbs', 'bread'], feeds=4, level=4, xp=16,
         loot=[find('meat_raw', 1, 2, 4), find('hide', .6)]),
]

PERKS = [
    dict(id='deep_breath', label='Deep breath', branch='body', skill='endurance', level=5, gives={'stamina': .15}, about='Every swing costs 15% less.'),
    dict(id='light_feet', label='Light feet', branch='body', skill='agility', level=5, gives={'quiet': .4}, about='Your steps are heard 40% less far.'),
    dict(id='thick_skin', label='Thick skin', branch='body', skill='defence', level=10, needs=['deep_breath'], gives={'armour': .12}, about='Wounds go 12% less deep.'),
    dict(id='lucky', label='Good nose', branch='body', skill='agility', level=12, needs=['light_feet'], gives={'luck': .35}, about='More to find in chests and pockets.'),
    dict(id='edge', label='Keen edge', branch='arms', skill='blades', level=5, gives={'weapon_damage': .12}, about='Weapons do 12% more.'),
    dict(id='from_behind', label='From behind', branch='arms', skill='blades', level=8, needs=['edge'], gives={'sneak_damage': 1.0}, about='Unseen blows do much more.'),
    dict(id='shield_wall', label='Rooted', branch='arms', skill='defence', level=5, gives={'guard': .5}, about='A heavy blow on the shield costs half.'),
    dict(id='master_arms', label='Master at arms', branch='arms', skill='blades', level=20, needs=['from_behind', 'shield_wall'], gives={'weapon_damage': .2}, about='Another 20%.'),
    dict(id='clean_cut', label='Clean cut', branch='woods', skill='woodcutting', level=5, gives={'tree_blows': .25}, about='Trees fall a quarter sooner.'),
    dict(id='thrift', label='Nothing wasted', branch='woods', skill='crafting', level=5, gives={'craft_save': .12}, about='Now and then a piece is left over.'),
    dict(id='quick_hands', label='Quick hands', branch='woods', skill='crafting', level=12, needs=['thrift'], gives={'craft_speed': .4}, about='Everything is made 40% faster.'),
    dict(id='feller', label='Feller', branch='woods', skill='woodcutting', level=20, needs=['clean_cut'], gives={'tree_blows': .4}, about='Another 40%.'),
    dict(id='ore_sense', label='Red streaks', branch='stone', skill='mining', level=5, gives={'ore': .6}, about='Much more ore from the same rock.'),
    dict(id='bellows', label='Bellows', branch='stone', skill='smithing', level=5, gives={'smelt_save': .15}, about='The fire takes less.'),
    dict(id='stone_breaker', label='Stone breaker', branch='stone', skill='mining', level=15, needs=['ore_sense'], gives={'stone_blows': .35}, about='Stone gives way a third sooner.'),
    dict(id='master_smith', label='Master smith', branch='stone', skill='smithing', level=20, needs=['bellows'], gives={'smelt_save': .15, 'weapon_damage': .08}, about='You know what to forge, and how to use it.'),
    dict(id='green_thumb', label='Green thumb', branch='land', skill='farming', level=5, gives={'farm_yield': 1}, about='One more from every harvest.'),
    dict(id='slow_hands', label='Slow hands', branch='land', skill='taming', level=5, gives={'tame_ease': .5, 'calm': .4}, about='Animals let you closer and trust you sooner.'),
    dict(id='good_cook', label='Watchful cook', branch='land', skill='cooking', level=5, gives={'cook_care': .15, 'food_heal': .2}, about='Less burnt, and it does more good.'),
    dict(id='butcher', label='Butcher', branch='land', skill='cooking', level=12, needs=['good_cook'], gives={'animal_loot': .6}, about='More meat and hide from every animal.'),
]

START = {'axe': 1, 'pickaxe': 1, 'wood_stick': 2, 'bread': 2, 'wheat_seed': 4}


def merge(have, new, key):
    at = {e.get(key) if not isinstance(e.get(key), list) else e[key][0]: e for e in have}
    for n in new:
        k = n[key] if not isinstance(n[key], list) else n[key][0]
        if k in at:
            at[k].update(n)
        else:
            have.append(n)


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'projects', 'the_medieval_experience', 'game.json')
    with open(path, encoding='utf-8') as f:
        game = json.load(f)
    s = game['survival']
    for i in ITEMS:  # the arms came with the weapon update; without it they are not made up here
        i.setdefault('group', next((e.get('group') for e in s['items'] if e['id'] == i['id']), 'materials'))
    known = {e['id'] for e in s['items']}
    merge(s['items'], [i for i in ITEMS if i['id'] in known or 'label' in i], 'id')
    merge(s['recipes'], [dict(r) for r in RECIPES], 'makes')
    for key, rows, by in (('containers', CONTAINERS, 'match'), ('gates', GATES, 'match'), ('animals', ANIMALS, 'id')):
        merge(s.setdefault(key, []), rows, by)
    s['veins'] = VEINS
    merge(game.setdefault('perks', []), PERKS, 'id')
    s['start'] = START
    ids = {e['id'] for e in s['items']}
    lost = sorted({n for r in s['recipes'] for n in list(r['needs']) + [r['makes']] + ([r['burns']] if r.get('burns') else []) if n not in ids})
    if lost:
        print('not in the item list:', ', '.join(lost))
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(game, f, indent=2, ensure_ascii=False)
        f.write('\n')
    print('%s: %d items, %d recipes, %d animals, %d kinds of boxes, %d knacks' % (os.path.basename(path), len(s['items']), len(s['recipes']), len(s['animals']), len(s['containers']), len(game['perks'])))


if __name__ == '__main__':
    main()
