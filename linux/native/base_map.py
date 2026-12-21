# SPDX-License-Identifier: GPL-3.0-or-later
"""Choose buildable sites and ore for a generated base battle on an external field."""
from base64 import b64encode
from struct import pack

from mission_test import to_ini
from trial_civilians import populate
from trial_overlays import bridge_rules, high_bridges, overlay_data, wood_bridges
from skirmish_map import connected, terrain, write_ground


def distance(a, b):
    return (a[0] - b[0])**2 + (a[1] - b[1])**2


def rectangle(x, y, width, height):
    return ((i, j) for i in range(x, x + width) for j in range(y, y + height))


def separate(options, spacing=10):
    """Minimize total displacement while keeping the requested spacing.

    Each list is sorted by cost and coordinates. Stop exploring a branch
    as soon as even the cheapest remaining sites cannot improve it.
    """
    lower = [0] * (len(options) + 1)
    for i in reversed(range(len(options))):
        lower[i] = lower[i + 1] + options[i][0][0]
    best = None

    def visit(cost, chosen):
        nonlocal best
        index = len(chosen)
        if index == len(options):
            best = (cost, chosen)
            return
        for penalty, site in options[index]:
            bound = cost + penalty + lower[index + 1]
            if best and (bound, chosen + (site,)) >= best:
                break
            if all(distance(site, other) >= spacing**2 for other in chosen):
                visit(cost + penalty, chosen + (site,))

    visit(0, ())
    return best[1] if best else ()


def plan(dims, tiles, starts, minerals, spans, air, *, naval_tiles=None):
    width, _, _, _, top, _, _ = dims
    reserved, links = high_bridges(tiles, spans)
    ground = {(x, y): h for x, y, h, flags in tiles if flags & 5 == 5}
    if not ground:
        raise ValueError("no passable ground in the playable area")
    # A foundation needs to be in both the map's local rectangle and the
    # height-adjusted radar area used by CellClass::Is_Clear_To_Build.
    flat = {(x, y): h for x, y, h, flags in tiles if flags & 7 == 7 and (x, y) not in reserved
            and x + y > width + 2 * top + h}

    def fits(x, y, w, h):
        z = flat.get((x, y))
        return z is not None and all(flat.get(p) == z for p in rectangle(x, y, w, h))

    yards = [(x, y) for x, y in flat if fits(x - 1, y - 1, 3, 3)]
    if not yards:
        raise ValueError("no flat ground for a base")

    def origin(start):
        # A narrow headland may be closer to a foundation across the water
        # than to any on its own island. Follow the waypoint's land first.
        if start in ground:
            x, y = start
            adjacent = [ground[p] for p in rectangle(x - 1, y - 1, 3, 3)
                        if p != start and p in ground]
            if start in links or any(abs(z - ground[start]) <= 1 for z in adjacent):
                return start
            if not adjacent:
                raise ValueError("no space for a base on an isolated starting cell")
        # Keep the old placement for impassable waypoints and single-cell
        # peaks cut off from all their land neighbors by cliffs.
        return min(yards, key=lambda p: distance(p, start))

    regions = []
    homes = []
    for start in starts:
        anchor = origin(start)
        region = next((part for part in regions if anchor in part), None)
        if region is None:
            if regions and not air:
                option = "aircraft or naval support" if not spans else "aircraft"
                raise ValueError(f"no land route between starting points. Enable {option} or choose other starts")
            region = connected(ground, anchor, links)
            regions.append(region)
        homes.append(region)
    area = set().union(*regions)
    flat = {p: h for p, h in flat.items() if p in area}

    def candidates(start, home):
        sites = []
        for x, y in yards:
            d = distance((x, y), start)
            # The vehicle tests the adjacent NW spot before deploying its
            # two-by-two yard at the vehicle's own cell.
            if d > 16**2 or (x, y) not in home:
                continue
            # Leave room for the five-cell workshop and the exit to its east.
            if not any(fits(x + i, y + j, 6, 3) for i, j in
                       ((3, -1), (-6, -1), (-1, 3), (-1, -4), (2, 2), (-5, 2))):
                continue
            free = sum(p in flat for p in rectangle(x - 5, y - 5, 12, 12))
            sites.append((2 * d + max(0, 120 - free), (x, y)))
        return sorted(sites)

    options = [candidates(start, home) for start, home in zip(starts, homes)]
    if not all(options):
        raise ValueError("no flat base and workshop site near every start")
    if naval_tiles is not None and len(regions) > 1:
        # On a larger island the original waypoint can be inland. Keep
        # the normal distance and factory limits but require room at sea.
        water, _, _ = shores(dims, tiles, naval_tiles)
        ports = dock_centres(water)
        options = [[(score, p) for score, p in choices if any(dock_candidates(p, ports))]
                   for choices in options]
        if not all(options):
            who = "both" if len(starts) == 2 else "all"
            raise ValueError(f"{who} bases need room for a shipyard near the starting point. Enable aircraft")
    sites = separate(options)
    if not sites:
        raise ValueError("not enough space for separate bases")

    def clear(p, radius):
        return all(distance(p, site) >= radius**2 for site in sites)

    # Resources can lie on other islands or beside a slope. Reserve only
    # the immediate deployment area and keep at least one accessible mine.
    imported = {p: n for p, n in minerals.items()
                if p in ground and p not in reserved and clear(p, 3)}
    if area.isdisjoint(imported):
        imported.clear()
    deposits = dict(imported)
    needs_ore = [(site, home) for site, home in zip(sites, homes) if home.isdisjoint(imported)]
    if needs_ore and len(regions) == 1:
        centre = tuple(sum(axis) // len(sites) for axis in zip(*sites))
        needs_ore.append((centre, area))
    for focus, home in needs_ore:
        positions = [p for p in flat if p in home and p not in deposits and clear(p, 5)]
        positions.sort(key=lambda p: (distance(p, focus), p))
        for x, y in positions:
            cells = set(rectangle(x, y, 3, 2))
            if cells <= home and fits(x, y, 3, 2) and cells.isdisjoint(deposits) and all(
                    clear(p, 5) for p in cells):
                deposits.update(dict.fromkeys(cells, 8))
                break
        else:
            if len(positions) < 6:
                raise ValueError("no space for ore near the bases")
            deposits.update(dict.fromkeys(positions[:6], 8))
    return sites, deposits, len(imported), len(regions)


def shores(dims, tiles, extra):
    width, _, _, _, top, _, _ = dims
    water, land, beach = {}, {}, {}
    for x, y, h, flags in tiles:
        if not flags & 1:
            continue
        kind = (flags >> 3) - 30
        if flags & 4:
            land[x, y] = h
        elif 0 <= kind < len(extra) and extra[kind][0] == 10:
            beach[x, y] = h
        elif (0 <= kind < len(extra) and extra[kind] == (9, 0)
              and x + y > width + 2 * top + h):
            water[x, y] = h
    return water, land, beach


def dock_centres(water):
    # Leave a free cell on all sides of each 3x3 shipyard.
    return {(x, y) for (x, y), height in water.items()
            if all(water.get(p) == height for p in rectangle(x - 2, y - 2, 5, 5))}


def dock_candidates(site, ports):
    # The centre must be within seven cells of a tile of the 2x2 base,
    # matching DisplayClass::Passes_Proximity_Check with Dock.Adjacent=5.
    a, b = site
    return (p for p in rectangle(a - 7, b - 7, 16, 16) if p in ports)


def ferry_route(dims, tiles, extra, sites, ore):
    """Find a dock and a dry assembly point for each base on a shared sea."""
    water, land, beach = shores(dims, tiles, extra)
    coast = {**land, **beach}
    if not water or not set(sites).issubset(connected({**water, **coast}, sites[0], {})):
        raise ValueError("no amphibious route between bases. Enable aircraft or choose other starts")

    homes = [connected(land, site, {}) for site in sites]
    # A hovercraft can approach the water via sand. Infantry must
    # assemble and disembark on the landward side of that strip.
    approaches = [connected(coast, site, {}) for site in sites] if beach else homes

    def touches(pool, home):
        # A cliff-bound lake may fit two docks even when the only
        # amphibious route between the bases is somewhere else.
        for x, y in pool:
            height = water[x, y]
            if any(q in home and abs(coast[q] - height) <= 1 for q in rectangle(x - 1, y - 1, 3, 3)):
                return True
        return False

    ports = dock_centres(water)
    choices = [set(dock_candidates(site, ports)) for site in sites]
    middle = tuple(sum(axis) // len(sites) for axis in zip(*sites))
    while all(choices):
        pool = connected(water, min(choices[0]), {})
        nearby = [points & pool for points in choices]
        choices[0] -= pool
        if not all(nearby) or not all(touches(pool, home) for home in approaches):
            continue
        locations = [sorted((distance(p, site), p) for p in points)
                     for site, points in zip(sites, nearby)]
        docks = separate(locations, spacing=6)
        if not docks:
            continue
        # A team can stop short of its precise waypoint. Keep water on
        # all sides and leave all shipyard exits clear.
        for x, y in sorted(pool, key=lambda p: (distance(p, middle), p)):
            if all(distance((x, y), dock) >= 5**2 for dock in docks) and all(
                    water.get(q) == water[x, y] for q in rectangle(x - 1, y - 1, 3, 3)):
                crossing = (x, y)
                break
        else:
            continue
        break
    else:
        who = "both" if len(sites) == 2 else "all"
        raise ValueError(f"{who} bases need room for a shipyard on the same water and a clear crossing. "
                         "Enable aircraft or choose other starts")

    def staging(site, home):
        # The team can stop two cells short. Leave enough dry land to
        # unload, clear of the yard, its early buildings and the ore.
        a, b = site
        choices = []
        for x, y in rectangle(a - 14, b - 14, 29, 29):
            p = x, y
            if p not in home or distance(p, site) < 6**2:
                continue
            if all(q in home and land[q] == land[p] and q not in ore for q in rectangle(x - 2, y - 2, 5, 5)):
                choices.append(p)
        if not choices:
            raise ValueError("not enough dry land for a ferry to load and unload near each base")
        return min(choices, key=lambda p: (distance(p, crossing) + distance(p, site), p))

    assembly = [staging(site, home) for site, home in zip(sites, homes)]
    return crossing, [(x - 1, y - 1) for x, y in docks], assembly


def harbor(dims, tiles, extra, sites, ore):
    """Find a reachable yard, a 3x3 dock and an adjoining 5x5 stretch of water."""
    width, _, _, _, top, _, _ = dims
    if (9, 0) not in extra:
        return None
    ground = {(x, y): h for x, y, h, flags in tiles if flags & 5 == 5}
    reached = connected(ground, sites[0], {})
    if not all(site in reached for site in sites):
        return None
    # Match the height-adjusted local radar check used by can_place.
    flat, water = {}, {}
    for x, y, h, flags in tiles:
        if not flags & 1 or x + y <= width + 2 * top + h:
            continue
        kind = (flags >> 3) - 30
        if 0 <= kind < len(extra) and extra[kind] == (9, 0):
            water[x, y] = h
        elif flags & 7 == 7 and (x, y) in reached and (x, y) not in ore:
            flat[x, y] = h

    def clear(area, x, y, size):
        height = area.get((x, y))
        return height is not None and all(area.get(cell) == height for cell in rectangle(x, y, size, size))

    # One clear row around the shipyard leaves room for any launch
    # direction. The water beyond it must accommodate the rally point.
    for x, y in sorted(water, key=lambda p: (distance(p, sites[0]), p)):
        if not clear(water, x - 1, y - 1, 5):
            continue
        for dx, dy in ((1, 0), (0, 1), (-1, 0), (0, -1)):
            u, v = x + 1 + 4 * dx, y + 1 + 4 * dy
            if not clear(water, u - 2, v - 2, 5):
                continue
            # The deploy check also visits the cell NW of the 2x2
            # construction yard. Dock Adjacent=5 allows a gap of five.
            for gap in range(4, 7):
                for offset in (0, 1, -1, 2, -2):
                    a = x + 1 - (gap + 1) * dx + offset * dy
                    b = y + 1 - (gap + 1) * dy + offset * dx
                    if clear(flat, a - 1, b - 1, 3):
                        return (a, b), (x, y), (u, v)
    return None


def overlay(positions, fill, marker):
    # OverlayPack and OverlayDataPack are 512-square grids of LCW blocks.
    def repeat(n):
        return pack("<BHB", 0xfe, n, fill) if n else b""

    cells = sorted(y * 512 + x for x, y in positions)
    blocks = bytearray()
    for start in range(0, 512**2, 8192):
        pos = start
        part = bytearray()
        for i in cells:
            if start <= i < start + 8192:
                part += repeat(i - pos) + bytes((0x81, marker))
                pos = i + 1
        part += repeat(start + 8192 - pos) + b"\x80"
        blocks += pack("<HH", len(part), 8192) + part
    return b64encode(blocks)


def install_ore(root, spans):
    # Two generated resource families, each with twelve flat variants
    # and eight slope variants. Image=2 from the small built-in field has
    # no slope sprites, so use Image=1 (ID 102) and Image=3 (ID 127).
    from production_mission_test import ore
    rules_path = root / "rulesmd.ini"
    rules = rules_path.read_text(encoding="ascii")
    if "0=Ore\n[Ore]\nImage=2" not in rules or "38=Pile38\n" not in rules:
        raise ValueError("missing trial resource rules")
    rules = rules.replace("0=Ore\n[Ore]\nImage=2", "0=Ore\n1=Crystal\n[Ore]\nImage=1")
    rules = rules.replace("38=Pile38\n", "38=Pile38\n" + "".join(
        f"{i}=Stone{i}\n" for i in range(39, 239 if wood_bridges(spans) else 147)))
    # NoUseTileLandType=no allows standard (non-corner) ramps to keep the overlay.
    rules += "\n[Crystal]\nValue=80\nGrowth=0\nSpread=0\nImage=3\nGrowthPercentage=0\nSpreadPercentage=0\n"
    for first, image in ((102, "PILE"), (127, "GEM")):
        for i in range(first, first + 20):
            rules += f"[Stone{i}]\nImage={image}\nLand=Tiberium\nTiberium=yes\nNoUseTileLandType=no\n"
    if spans:
        rules += bridge_rules(root, spans, "Pile")
    rules_path.write_bytes(to_ini(rules))
    (root / "GEM.SHP").write_bytes(ore(rich=True))


def field_ore(root, deposits, spans):
    install_ore(root, spans)
    return overlay_data(spans, deposits)


def build_field(root, field, starts, *, air=False, naval=False, suggest_coast=False,
                seat=1, tech_sites=False, dialog=False):
    """Plan both the setup preview and the game with the same list of available sites."""
    dims, points, tiles, packed, extra, minerals, spans, objects = field
    w, h, base, x, y, dx, dy = dims
    if not 2 <= len(starts) <= 8 or not all(1 <= n <= len(points) for n in starts):
        raise ValueError(f"choose {len(starts)} starts numbered 1 to {len(points)}")
    if not all(points[n - 1][2] for n in starts):
        raise ValueError("starting point outside playable area")
    selected = [points[n - 1][:2] for n in starts]
    if len(set(selected)) != len(selected):
        raise ValueError("starting points must be different")
    tiles, scenery = populate(root, dims, tiles, selected, minerals, spans, objects,
                              tech_sites=tech_sites, preview=dialog)
    ferry = naval and not air and not spans
    sites, ore, imported, regions = plan(dims, tiles, selected, minerals, spans, air or ferry,
                                         naval_tiles=extra if ferry else None)
    coast = None
    routes = {}
    if regions > 1 and ferry:
        from trial_naval import landing_orders
        crossing, docks, assembly = ferry_route(dims, tiles, extra, sites, ore)
        coast = sites[seat - 1], docks[seat - 1], crossing
        routes = {90: assembly[1], 91: crossing, 92: assembly[0]}
        landing = "[TrialLanding]\nEnabled=yes\n"
        if len(sites) > 2:
            # The AI must choose its own rally point and a hostile shore.
            # Use the same waypoints for every peer, independent of the camera.
            routes.update(enumerate(assembly, 100))
            routes.update(enumerate(docks, 110))
            landing += "MultiIsland=yes\n"
        (root / "aimd.ini").write_bytes(to_ini(landing_orders(waypoints=True)))
        with (root / "rulesmd.ini").open("ab") as stream:
            stream.write(to_ini(landing))
    header = f"""[Map]
Size=0,0,{w},{h}
LocalSize={x},{y},{dx},{dy}
Level={base}
Theater=TEMPERATE
[Header]
NumberStartingPoints={len(sites)}
"""
    header += "".join(f"Waypoint{i+1}={u},{v}\n" for i, (u, v) in enumerate(sites))
    header += "[Waypoints]\n" + "".join(f"{i}={v*1000+u}\n" for i, (u, v) in enumerate(sites))
    if routes:
        # Slots 0..7 are reserved for players. MOVE takes a waypoint ID
        # and does not truncate coordinates at the MOVECELL limit of 128.
        header += "".join(f"{i}={v*1000+u}\n" for i, (u, v) in routes.items())
    path = root / "mission.map"
    if dialog:
        # The setup process needs only the preview, map bounds and sites.
        # Keep the INI and gameplay coordinates of the actual match intact.
        from skirmish_preview import dialog_sections
        picture, markers = dialog_sections(dims, tiles, sites, ore, spans, extra)
        prefix = path.read_bytes().split(b"[PREVIEW]", 1)[0]
        geometry = to_ini(header[:header.index("[Header]")])
        waypoints = to_ini(header[header.index("[Waypoints]"):])
        path.write_bytes(prefix + picture + geometry + markers + waypoints)
        return regions, None
    write_ground(root, tiles, extra, spans)
    prefix = path.read_bytes().split(b"[Map]", 1)[0]
    data = prefix + to_ini(header) + terrain(packed)
    if imported:
        data += field_ore(root, ore, spans)
        rich = sum(n > 15 for n in ore.values())
        tally = sum(n & 15 for n in ore.values())
        source = f"{imported} of {len(minerals)} map deposits, {rich} rich, {tally} ore units."
        if imported != len(ore):
            source += f" Added {len(ore)-imported} deposits on islands without ore."
    elif spans:
        data += field_ore(root, ore, spans)
        source = "Generated buildings, AI and ore."
    else:
        data += b"[OverlayPack]\r\n1=" + overlay(ore, 255, 27) + b"\r\n"
        data += b"[OverlayDataPack]\r\n1=" + overlay(ore, 0, 8) + b"\r\n"
        source = "Generated buildings, AI and ore."
    path.write_bytes(data + scenery)
    waypoints = ", ".join(map(str, selected))
    yards = ", ".join(map(str, sites))
    print(f"ra2: base field {w}x{h}, starts {waypoints}, yards {yards}. {source}", flush=True)
    if routes:
        print(f"ra2: {regions} separate land areas, ferry route enabled", flush=True)
    elif regions > 1:
        print(f"ra2: {regions} separate land areas, aircraft enabled", flush=True)
    # A camera hint is local to this match, never part of the scenario
    # or its save identifier. Do not give away unexplored terrain.
    if suggest_coast and not spans and not coast:
        # Only the hint is local. Keep the map and AI scripts byte-for-byte
        # identical for everyone, including guests watching their replay.
        local_first = sites[seat - 1:] + sites[:seat - 1]
        coast = harbor(dims, tiles, extra, local_first, ore)
    return regions, coast if suggest_coast else None
