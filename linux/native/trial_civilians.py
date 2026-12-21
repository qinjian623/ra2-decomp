# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the trial's own trees and garrisonable houses at map positions."""
from mission_art import shapes
from mission_test import archive, raw_shape, to_ini
from production_mission_test import Sprite
from trial_overlays import high_bridges


def register_building(rules, name):
    # Trial buildings use consecutive IDs. Keep any optional buildings in
    # place when adding a watchtower or the map's neutral shelters.
    before, header, tail = rules.partition("[BuildingTypes]\n")
    if not header:
        return rules + f"[BuildingTypes]\n0={name}\n"
    entries, start, rest = tail.partition("[")
    index = sum("=" in line for line in entries.splitlines())
    return f"{before}{header}{entries}{index}={name}\n{start}{rest}"


def tree_sprite(evergreen):
    frames = []
    for n in range(8):
        image = Sprite(54, 108)
        image.fill(24, 30, 6, 26, 8)
        image.fill(27, 30, 2, 26, 12)
        if not evergreen:
            for dx in (-1, 1):
                for i in range(10):
                    image.fill(26+dx*i, 39-i, 3, 3, 8)
            for x, y, radius in ((16, 34, 12), (36, 35, 13), (26, 25, 15), (30, 18, 10), (20, 21, 8)):
                if y < n * 6:
                    continue
                image.disk(x, y, radius, 7)
                image.disk(x-1, y-2, radius-1, 4)
                image.disk(x-4, y-3, radius//2, 6)
                image.disk(x-3, y-5, 2, 13)
            frames.append(image.pixels)
            continue
        for level in range(4):
            radius = 21 - level * 4
            x, y = 27, 40 - 8 * level
            if n > 1 and level + n > 6:
                continue
            for dy in range(radius):
                r = radius - dy
                shade = 3 + (level + dy) % 2
                image.fill(x-r, y-dy, r*2, 1, 7)
                image.fill(x-r, y-dy, r, 1, shade)
                image.fill(x-r, y-dy, max(1, r//2), 1, 6)
            for dx in range(-radius, radius, 5):
                image.fill(x+dx, y, 4, (dx*7 + level) % 4, 7 if dx >= 0 else 3)
        frames.append(image.pixels)
    shadow = Sprite(54, 108)
    shadow.disk(31, 54, 17, 1)
    return shapes(54, 108, frames + [shadow.pixels] * len(frames))


def shelter():
    frames = []
    for frame in range(4):
        damaged = frame % 2
        image = Sprite(120, 144)
        box = image.block
        box(1, 1, 28, 28, 0, 3, 35, 33, 34)
        box(3, 3, 23, 23, 3, 28, 36, 11, 14)
        for n in (6, 13, 20):
            for z in (9, 21):
                color = 33 if damaged else 42 if (z + n) % 3 else 43
                box(26, n, 1, 3, z, 5, 32, 32, color)
                box(n, 26, 3, 1, z, 5, 32, color, 32)
        box(10, 26, 6, 2, 3, 13, 36, 33, 34)
        box(8, 25, 10, 4, 16, 2, 25, 22, 24)
        for step in range(7):
            box(2+step, 2+step, 25-2*step, 25-2*step, 31+2*step, 2,
                34 if damaged else 35, 32, 33 if damaged else 34)
        box(9, 9, 11, 11, 45, 2, 35 if damaged else 36, 33, 34)
        box(16, 8, 3, 3, 45, 6, 33, 8, 11)
        # BuildingClass chooses frame 2 when troops have moved inside.
        if frame >= 2:
            image.fill(58, 27, 2, 27, 32)
            image.fill(60, 28, 16, 10, 23)
            image.fill(60, 28, 16, 2, 28)
            image.fill(60, 37, 16, 2, 19)
            image.fill(65, 31, 3, 4, 38)
            image.fill(69, 31, 3, 4, 38)
        frames.append(image.pixels)
    shadow = Sprite(120, 144)
    shadow.block(2, 2, 27, 27, 0, 0, 1)
    return shapes(120, 144, frames + [shadow.pixels]*4)


def import_sites(objects, land, reserved):
    """Use only the three native map tags recognized by civilian().

    Coordinates and strength are from the battlefield. Its owner text, art,
    triggers and rules are never used. All three trial models are 2 by 2.
    """
    from mission_technology import SITES
    sites = []
    taken = set(reserved)
    for kind, x, y, strength, _ in sorted(objects, key=lambda item: item[:4], reverse=True):
        if not 3 <= kind < 3 + len(SITES) or not 0 < strength <= 256:
            continue
        cells = {(x, y), (x + 1, y), (x, y + 1), (x + 1, y + 1)}
        if ((x, y) not in land or not taken.isdisjoint(cells) or
                any(land.get(p) != land[x, y] for p in cells)):
            continue
        taken.update(cells)
        sites.append(f"Neutral,{SITES[kind - 3]},{strength},{x},{y},0,None,0,0,1,0,0,None,None,None,0,0")
    print(f"ra2: {len(sites)} neutral tech sites", flush=True)
    return sites, taken.difference(reserved)


def populate(root, dims, tiles, starts, minerals, spans, placements, *, tech_sites=False, preview=False):
    objects, bind_scenery = placements
    if not objects and not tech_sites:
        return tiles, b""
    # Reserve existing bridge decks, deposits and spawn cells. Fit the
    # generated 2x2 foundation entirely on clear, level ground.
    width, _, _, _, top, _, _ = dims
    heads = {}
    reserved, _ = high_bridges(tiles, spans, heads=heads)
    reserved.update(starts)
    reserved.update(minerals)
    land = {(x, y): z for x, y, z, flags in tiles if flags & 7 == 7 and
            x+y > width + 2*top + z and (x, y) not in reserved}
    trees, buildings, taken = [], [], set()
    selected = []
    # Local image names cannot affect overlap priority, even for duplicate
    # placements. Preserve the original four-field ordering and stable ties.
    scenery = [item for item in objects if item[0] in (1, 2)]
    for kind, x, y, strength, stem in sorted(scenery, key=lambda item: item[:4], reverse=True):
        size = 2 if kind == 2 else 1
        cells = {(x+i, y+j) for i in range(size) for j in range(size)}
        if ((x, y) not in land or not taken.isdisjoint(cells) or
                any(land.get(p) != land[x, y] for p in cells)):
            continue
        taken.update(cells)
        if stem:
            selected.append((kind, x, y, stem))
        if kind == 2:
            buildings.append(f"{len(buildings)}=Neutral,Shelter,{strength},{x},{y},0,None,0,0,1,0,0,None,None,None,0,0")
        else:
            tree = "Pine" if x % 2 == 0 else "Ash"
            trees.append(f"{1000*y+x}={tree}")
    # Keep houses and trees (including their local artwork) unchanged.
    shelters = len(buildings)
    sites = []
    huts = []
    if tech_sites:
        sites, footprints = import_sites(objects, land, taken.union(spans))
        taken.update(footprints)
        buildings.extend(f"{i}={row}" for i, row in enumerate(sites, shelters))
        if spans:
            from bridge_hut import repair_huts
            huts = repair_huts(objects, land, taken, spans, heads)
            for x, y, strength in huts:
                buildings.append(f"{len(buildings)}=Neutral,RepairHut,{strength},{x},{y},0,None,0,0,1,0,0,None,None,None,0,0")
                taken.add((x, y))
    if not taken:
        return tiles, b""
    tiles = [(x, y, z, flags & ~6 if (x, y) in taken else flags) for x, y, z, flags in tiles]
    if preview:
        return tiles, b""
    if selected:
        bind_scenery(selected)
    path = root / "rulesmd.ini"
    rules = path.read_text(encoding="ascii")
    art, data = "", []
    if trees:
        data.extend(("[Terrain]", *trees))
    if trees and "[TerrainTypes]" not in rules:
        (root / "PINE.TEM").write_bytes(tree_sprite(True))
        (root / "ASH.SHP").write_bytes(tree_sprite(False))
        rules = rules.replace("Wood=no\n", "Wood=yes\n")
        rules += """[TerrainTypes]
0=Pine
1=Ash
[Ash]
Image=ASH
Strength=32
Crushable=no
Armor=wood
IsFlammable=no
[Pine]
Image=PINE
Strength=32
Crushable=no
Armor=wood
IsFlammable=no
"""
        art += "[ASH]\nFoundation=1x1\nTheater=no\n[PINE]\nFoundation=1x1\nTheater=yes\n"
    if buildings:
        data.extend(("[Structures]", *buildings))
    if shelters and "[Shelter]" not in rules:
        (root / "LODGE.SHP").write_bytes(shelter())
        if "[BuildingTypes]" in rules:
            rules = rules.replace("[Walker]\n", "[Walker]\nOccupier=yes\nOccupyWeapon=ProbeBeam\n")
        else:
            # The scout mission normally has no buildings or building depth plane.
            colors = bytearray((root / "Isotem.pal").read_bytes())
            colors[3:6] = bytes([3, 4, 5])
            (root / "TEMPERAT.PAL").write_bytes(colors)
            (root / "conqmd.mix").write_bytes(archive({"WRENCH.SHP": raw_shape(), "POWEROFF.SHP": raw_shape(),
                                                      "BUILDNGZ.SHA": raw_shape(512, 640, 1, 65)}))
        rules = register_building(rules, "Shelter")
        rules += """[Shelter]
Name=Shelter
Image=LODGE
Strength=320
Armor=wood
TechLevel=-1
Owner=Neutral
Cost=0
Power=0
Sight=7
CanBeOccupied=yes
CanOccupyFire=yes
MaxNumberOccupants=3
ShowOccupantPips=no
BaseNormal=no
Insignificant=yes
Unsellable=yes
ClickRepairable=no
"""
        art += """[LODGE]
Foundation=2x2
Height=2
Remapable=yes
NewTheater=no
ZShapePointMove=24,0
MuzzleFlash0=-15,8
MuzzleFlash1=0,-10
MuzzleFlash2=15,8
"""
    if huts:
        from bridge_hut import install_hut
        rules, hut_art = install_hut(root, rules)
        art += hut_art
        print(f"ra2: {len(huts)} bridge repair huts", flush=True)
    path.write_bytes(to_ini(rules))
    with (root / "artmd.ini").open("ab") as output:
        output.write(to_ini(art))
    print(f"ra2: {len(trees)} trees and {shelters} shelters, "
          f"{len(scenery)-len(trees)-shelters} skipped", flush=True)
    return tiles, to_ini("\n".join(data) + "\n")
