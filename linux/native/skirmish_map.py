# SPDX-License-Identifier: GPL-3.0-or-later
"""Use an external map's geometry for the generated scout skirmish."""
from base64 import b64encode
from io import BytesIO
from struct import iter_unpack, pack_into
import subprocess

from battlefield_reference import map_directory, split_reference, valid_map_name
from mission_test import to_ini
from mission_art import tile
from trial_civilians import populate
from trial_overlays import HIGH_BRIDGES, bridge_rules, high_bridges, overlay_data, wood_bridges
from tiles_test import record, tmp


class MapReader:
    """Keep terrain and scenery locations separate for each campaign chapter."""
    def __init__(self, command, game_dir):
        self.command = command
        self.game_dir = game_dir.resolve()
        self.graphics = {}
        self.scenery = {}

    def configure(self, env):
        # The graphics directory is local. It must not enter a replay,
        # a save identifier or the settings exchanged by network players.
        env.pop("RA2_TRIAL_MODEL_DIR", None)
        # Only an explicit local file opts the trial into custom images and models.
        # Never derive model choices from the host, replay or external map.
        try:
            if any(p.name.casefold() == "trialart.ini" and p.is_file() for p in self.game_dir.iterdir()):
                env["RA2_TRIAL_MODEL_DIR"] = str(self.game_dir)
        except OSError:
            pass
        for kind, folders in (("TILE", self.graphics), ("SCENERY", self.scenery)):
            for chapter in range(17):
                key = f"RA2_TRIAL_{kind}_DIR_{chapter}"
                if chapter in folders:
                    env[key] = str(folders[chapter])
                else:
                    env.pop(key, None)
        if self.scenery:
            env["RA2_TRIAL_SCENERY_GAME_DIR"] = str(self.game_dir)
        else:
            env.pop("RA2_TRIAL_SCENERY_GAME_DIR", None)


def read_field(root, reader, name, *, mission=False, chapter=0, tile_root=None):
    source, selection = split_reference(name)
    # Entries from the menu may be inside the game directory's map MIX files.
    # Let the engine resolve those names, including case differences.
    local = map_directory(source.parent)
    if not valid_map_name(selection):
        raise ValueError("expected a .yrm, .mpr, .map, .yro, .mmx or .zip map, or a package entry "
                         "such as MAPS.zip:PACK.yro:NAME.MAP")
    inspect = "--inspect-mission-map" if mission else "--inspect-skirmish-map"
    if chapter:
        inspect = "--inspect-campaign-map"
    command = [*reader.command, inspect, selection]
    if local != reader.game_dir:
        command.append(reader.game_dir)
    data = subprocess.run(command, cwd=local, capture_output=True, timeout=30)
    if data.returncode:
        raise ValueError(data.stderr.decode(errors="replace").strip() or "could not read map")
    source = BytesIO(data.stdout)
    w, h, base, x, y, dx, dy, n = map(int, source.readline().split())
    points = [tuple(map(int, source.readline().split())) for _ in range(n)]
    count, known, materials, from_game = map(int, source.readline().split())
    extra = [tuple(map(int, source.readline().split())) for _ in range(materials)]
    objects = []
    for _ in range(int(source.readline())):
        kind, i, j, strength, *stem = source.readline(96).split()
        objects.append((int(kind), int(i), int(j), int(strength), stem[0] if stem else b""))
    theater = source.readline(64)
    if not theater.endswith(b"\n"):
        raise ValueError("incomplete terrain reference")

    def bind_scenery(selected):
        # The map's directory takes precedence even if the terrain came
        # from --game-dir. Record only objects accepted by populate().
        art = f"trial-civilians-{chapter}.txt" if chapter else "trial-civilians.txt"
        with (root / art).open("xb") as binding:
            binding.write(theater)
            for item in selected:
                binding.write(b"%d %d %d %s\n" % item)
        reader.scenery[chapter] = local

    if known:
        print(f"ra2: {known} of {count} cells have TMP terrain properties", flush=True)
    if count != (2 * w - 1) * h:
        raise ValueError("incomplete terrain data")
    if known:
        if not 0 < known <= count:
            raise ValueError("incomplete terrain graphics")
        reader.graphics[chapter] = reader.game_dir if from_game else local
        art = f"trial-tiles-{chapter}.txt" if chapter else "trial-tiles.txt"
        # The skirmish dialog can discard this preview before starting.
        with ((tile_root or root) / art).open("xb") as binding:
            binding.write(theater)
            for _ in range(known):
                line = source.readline(64)
                if not line.endswith(b"\n"):
                    raise ValueError("incomplete terrain reference")
                binding.write(line)
    # Little-endian x, y, elevation, bit flags (1 local, 2 flat, 4 passable, type << 3).
    # Byte 8 holds a deposit's amount in the low four bits and its
    # class in the high four bits (0 ordinary, 1 rich). Zero means none.
    # The final two bytes hold the bridge overlay and its lane or frame.
    sites = source.read(count * 10)
    if len(sites) != count * 10:
        raise ValueError("incomplete construction sites")
    cells, deposits, spans = [], {}, {}
    for i, j, level, flags, ore, span, lane in iter_unpack("<HHBHBBB", sites):
        cells.append((i, j, level, flags))
        if ore:
            deposits[i, j] = ore
        if span:
            spans[i, j] = span, lane
    high = sum(span in HIGH_BRIDGES for span, _ in spans.values())
    if high:
        print(f"ra2: {high} high bridge spans", flush=True)
    if len(spans) > high:
        holes = sum(span in (100, 101) for span, _ in spans.values())
        print(f"ra2: {len(spans)-high} low bridge cells, {holes} broken", flush=True)
    return (w, h, base, x, y, dx, dy), points, cells, source.read(), extra, deposits, spans, (objects, bind_scenery)


def connected(ground, origin, links):
    # Ground units can move diagonally between flat tiles, including gaps
    # between cliff corners. A generated slope only spans one height step.
    reached = {origin}
    pending = [origin]
    while pending:
        x, y = pending.pop()
        h = ground[x, y]
        for q in links.get((x, y), ()):
            if q in ground and q not in reached:
                reached.add(q)
                pending.append(q)
        for q in ((x + 1, y), (x, y + 1), (x - 1, y), (x, y - 1),
                  (x + 1, y + 1), (x + 1, y - 1), (x - 1, y + 1), (x - 1, y - 1)):
            if q not in reached and abs(ground.get(q, -99) - h) <= 1:
                reached.add(q)
                pending.append(q)
    return reached


def terrain(packed):
    encoded = b64encode(packed)
    return b"[IsoMapPack5]\r\n" + b"".join(
        b"%d=%s\r\n" % (i // 288 + 1, encoded[i:i + 288]) for i in range(0, len(encoded), 288))


def ground_palette(root, terrain):
    # Six groups of eight shades for low, middle and high ground, and
    # eight rock colours. Preserve the unit and house colour ranges.
    colors = bytearray((root / "Isotem.pal").read_bytes())
    index = 48
    shades = [(72, 106, 94), (112, 123, 99), (96, 125, 91),
              (143, 140, 101), (123, 145, 109), (153, 146, 114), (96, 87, 78)]
    if terrain:
        shades.extend([(52, 100, 140), (157, 198, 210), (131, 117, 96),
                       (102, 115, 81), (178, 163, 120), (83, 84, 82)])
    for red, green, blue in shades:
        for offset in (-44, -18, -8, 0, 5, 12, 19, 28):
            colors[index*3:index*3+3] = bytes((c + offset) // 4 for c in (red, green, blue))
            index += 1
    (root / "Isotem.pal").write_bytes(colors)


def ground_record(kind, left, right, extra):
    # A TMP stores the 900 pixels of its diamond compactly. The optional
    # rectangle above it uses transparency. It can be clipped separately
    # when the player scrolls the base diamond below the visible window.
    if kind < 30:
        level, face = divmod(kind, 10)
        material, ramp = 0, max(0, face - 1)
        start = 48 + level * 16 + 8 * int(face != 0)
    else:
        material, ramp = extra[kind-30]
        start = {0: 48, 1: 112, 6: 144, 7: 96, 9: 104, 10: 136, 11: 120, 14: 128}[material]
    texture = bytes(start + n for n in tile(43 + kind)[52:])
    depth = bytes(30 - y for y in range(29) for _ in range(60 - 4 * abs(y - 14)))
    rise = 15 * max(left, right)
    if not rise:
        return record(0, depth=0, kind=material, ramp=ramp)[:52] + texture + depth
    walls = bytearray(60 * (rise + 14))
    wall_depth = bytearray(len(walls))
    for x in range(60):
        top = 14 - min(x, 59 - x) // 2
        height = 15 * (left if x < 30 else right)
        for dy in range(height):
            at = (rise + top - 1 - dy) * 60 + x
            shade = (2 if x < 30 else 4) + int((x * 17 + dy * 97) % 11 == 0)
            if dy < 2 or (x + 3 * (dy // 7)) % 14 == 0:
                shade -= 1
            if height == 15 and ramp:
                walls[at] = start + shade
            else:
                walls[at] = 96 + (6 if dy == height - 1 else shade)
            wall_depth[at] = 31 - top
    head = bytearray(record(0, depth=0, kind=material, ramp=ramp, extra=walls, extra_width=60)[:52])
    pack_into("<ii", head, 20, 0, -rise)
    return head + texture + depth + walls + wall_depth


def add_contours(contours, tiles):
    # Compute the relief within one map. Across chapters, the same cell
    # coordinates may refer to different heights.
    heights = {(x, y): h for x, y, h, _ in tiles}
    for x, y, h, flags in tiles:
        left = max(0, heights.get((x - 1, y), h) - h)
        right = max(0, heights.get((x, y - 1), h) - h)
        contours.setdefault(flags >> 3, set()).add(left + 15 * right)


def write_ground(root, tiles, extra, spans, *, contours=None):
    high = any(piece in HIGH_BRIDGES for piece, _ in spans.values())
    wood = wood_bridges(spans)
    ground_palette(root, extra or high)
    if extra or spans:
        # The trial rules, map and generated tiles must agree about passable
        # terrain. Keep the number-to-material table in the compared rules,
        # so two maps with the same cell indices cannot disagree over water.
        rules = ["[TrialTerrain]"]
        rules += [f"{n+30}={material},{ramp}" for n, (material, ramp) in enumerate(extra)]
        # PASSABLE_BEACH is outside MZONE_INFANTRY and MZONE_NORMAL.
        # Do not let a barracks choose an exit that its infantry cannot
        # walk away from. Keep rules unchanged on maps without beaches.
        beach = any(kind == 10 for kind, ramp in extra)
        for name in ("Water", "Rock", "Beach", "Ice", "Railroad", "Rough", "Road"):
            rate = 0 if name in ("Water", "Rock") or (beach and name == "Beach") else 100
            rules.extend((f"[{name}]", f"Foot={rate}%", f"Wheel={rate}%", f"Track={rate}%",
                          "Buildable=yes" if name == "Road" else "Buildable=no"))
            if beach and name == "Beach":
                rules.extend(("Hover=100%", "Float=0%"))
        with (root / "rulesmd.ini").open("ab") as stream:
            stream.write(to_ini("\n" + "\n".join(rules) + "\n"))
    if contours is None:
        contours = {}
        add_contours(contours, tiles)
    groups = {kind: {0} | contours.get(kind, set()) for kind in range(30 + len(extra))}
    # Three decimal digits and the letter for a tile variant must still
    # fit into a DOS basename.
    prefix = "Zone" if len(groups) >= 100 else "Ground"
    for kind, variants in groups.items():
        flat = ground_record(kind, 0, 0, extra)
        cells = [flat] * (max(variants) + 1)
        for n in variants - {0}:
            cells[n] = ground_record(kind, n % 15, n // 15, extra)
        (root / f"{prefix.lower()}{kind+1:02}.tem").write_bytes(tmp(*cells))
    theater = f"[TileSet0000]\nFileName={prefix}\nTilesInSet={len(groups)}\n"
    if high:
        # Each high bridge head needs the engine's BridgeSet indices and
        # sub-tiles. All the generated abutments use our own road surface.
        theater += ("[General]\nBridgeSet=1\nBridgeTopLeft1=1\nBridgeTopLeft2=2\n"
                    "BridgeBottomRight1=3\nBridgeBottomRight2=3\nBridgeTopRight1=4\nBridgeTopRight2=5\n"
                    "BridgeBottomLeft1=6\nBridgeBottomLeft2=6\nBridgeMiddle1=7\nBridgeMiddle2=12\n"
                    "[TileSet0001]\nFileName=Bank\nTilesInSet=16\n")
        if wood:
            theater = theater.replace("BridgeSet=1\n", "BridgeSet=1\nWoodBridgeSet=2\n")
            theater += "[TileSet0002]\nFileName=Truss\nTilesInSet=16\n"
        road = ground_record(30, 0, 0, [(11, 0)])
        # Top and bottom in each direction, then five pier states per axis.
        sizes = [(3, 5)]*2 + [(2, 5)] + [(5, 3)]*2 + [(5, 2)] + [(2, 5)]*5 + [(5, 2)]*5
        for index, (width, height) in enumerate(sizes):
            records = [road] * (width * height)
            if index in (0, 1, 3, 4):
                vertical = index >= 3
                land = 9 if index in (1, 4) else 0
                records[12 if vertical else 8] = ground_record(
                    30, 0 if vertical else 4, 4 if vertical else 0, [(land, 0)])
            bank = bytearray(tmp(*records))
            pack_into("<II", bank, 0, width, height)
            (root / f"bank{index+1:02}.tem").write_bytes(bank)
            if wood:
                (root / f"truss{index+1:02}.tem").write_bytes(bank)
    (root / "TemperatMD.ini").write_bytes(to_ini(theater))


def skirmish_map(root, command, name, starts=(1, 2)):
    dims, points, tiles, packed, extra, minerals, spans, objects = read_field(root, command, name)
    w, h, base, x, y, dx, dy = dims
    if not all(1 <= n <= len(points) for n in starts):
        raise ValueError(f"choose two starts numbered 1 to {len(points)}")
    a, b = [points[n-1][:2] for n in starts]
    if a == b:
        raise ValueError("starting points must be different")
    if not all(points[n-1][2] for n in starts):
        raise ValueError("starting point outside playable area")
    tiles, scenery = populate(root, dims, tiles, (a, b), minerals, spans, objects)
    if extra or spans or scenery:
        # A water-only start has no ground vehicle spawn. Reject disconnected
        # choices before either player starts waiting for the other.
        ground = {(i, j): z for i, j, z, flags in tiles if flags & 5 == 5}
        if a not in ground or b not in ground:
            raise ValueError("scouts need passable ground at both starting points")
        _, links = high_bridges(tiles, spans)
        if b not in connected(ground, a, links):
            raise ValueError("no land route between starting points")
    body = f"""[Map]
Size=0,0,{w},{h}
LocalSize={x},{y},{dx},{dy}
Level={base}
Theater=TEMPERATE
[Header]
NumberStartingPoints=2
Waypoint1={a[0]},{a[1]}
Waypoint2={b[0]},{b[1]}
[Waypoints]
0={a[1]*1000+a[0]}
1={b[1]*1000+b[0]}
"""
    write_ground(root, tiles, extra, spans)
    path = root / "mission.map"
    prefix = path.read_bytes().split(b"[Map]", 1)[0]
    data = prefix + to_ini(body) + terrain(packed)
    if spans:
        rules = "\n[OverlayTypes]\n" + "".join(f"{i}=Stone{i}\n" for i in range(239 if wood_bridges(spans) else 102))
        with (root / "rulesmd.ini").open("ab") as stream:
            stream.write(to_ini(rules + bridge_rules(root, spans)))
        data += overlay_data(spans)
    path.write_bytes(data + scenery)
    print(f"ra2: scout map {w}x{h}, {(2*w-1)*h} cells, starts {a}, {b}. "
          "Using trial forces in place of preplaced armies.", flush=True)
