# SPDX-License-Identifier: GPL-3.0-or-later
"""Encode external map objects using the trial's own artwork and rules."""
from base64 import b64encode
from struct import pack

from mission_art import shapes

# Both high bridge families have 18 frames and separate map tile sets.
WOOD_BRIDGES = (237, 238)
HIGH_BRIDGES = (24, 25, *WOOD_BRIDGES)
VERTICAL_BRIDGES = (25, 238)


def wood_bridges(spans):
    return any(piece in WOOD_BRIDGES for piece, _ in spans.values())


def lcw_block(data):
    # Keep long runs of identical cells as LCW repeats. LCW literal runs
    # hold at most 63 bytes. A block may start with either command.
    encoded = bytearray()

    def literal(a, b):
        for offset in range(a, b, 63):
            chunk = data[offset:min(offset + 63, b)]
            encoded.append(0x80 | len(chunk))
            encoded.extend(chunk)

    pos = start = 0
    while pos < len(data):
        end = pos + 1
        while end < len(data) and data[end] == data[pos]:
            end += 1
        if end - pos >= 6:
            literal(start, pos)
            encoded += pack("<BHB", 0xfe, end - pos, data[pos])
            start = end
        pos = end
    literal(start, len(data))
    encoded.append(0x80)
    return pack("<HH", len(encoded), len(data)) + encoded


def overlay_section(name, cells):
    packed = b64encode(b"".join(lcw_block(cells[i:i+8192]) for i in range(0, len(cells), 8192)))
    return b"[" + name + b"]\r\n" + b"".join(
        b"%d=%s\r\n" % (i // 288 + 1, packed[i:i + 288]) for i in range(0, len(packed), 288))


def overlay_data(spans, deposits=None):
    kinds = bytearray([255]) * (512**2)
    amounts = bytearray(512**2)
    if deposits:
        for (x, y), n in deposits.items():
            kinds[x + y * 512] = 127 if n > 15 else 102
            amounts[x + y * 512] = n & 15
    for (x, y), (span, lane) in spans.items():
        kinds[x + y * 512], amounts[x + y * 512] = span, lane
    return overlay_section(b"OverlayPack", kinds) + overlay_section(b"OverlayDataPack", amounts)


def deck(vertical, damaged, broken):
    # A 60 by 30 isometric cell. The outer lanes carry guard rails and
    # the centre lane carries a broken yellow line along the bridge.
    images = []
    for lane in range(3):
        frame = bytearray(60 * 32)
        for y in range(30):
            for x in range(60):
                u = x - 30 + 2*y + 1
                v = 30 - x + 2*y
                if vertical:
                    u, v = v, u
                if not (0 <= u < 60 and 0 <= v < 60):
                    continue
                rail = (lane == 0 and v < 7) or (lane == 2 and v >= 53)
                color = 10 + (u // 10) % 2
                if u % 10 <= 1:
                    color = 8
                if rail:
                    color = 36 if u % 20 < 5 else 34
                if lane == 1 and 28 <= v <= 32 and u < 38:
                    color = 43
                if damaged and abs(u - 24 - (v * 19) % 13) < 4:
                    color = 33
                if broken:
                    color = 40 if u < 6 or u > 54 else 0
                frame[(y + 1) * 60 + x] = color
        images.append(frame)
    return shapes(60, 32, images + [bytes(60 * 32)] * 3)


def high_bridges(tiles, spans, *, heads=None):
    """Reserve the footprint and connect only the banks of complete roads."""
    rows = {}
    for (x, y), (piece, _) in spans.items():
        if piece in HIGH_BRIDGES:
            line, pos = (x, y) if piece in VERTICAL_BRIDGES else (y, x)
            rows.setdefault((piece, line), []).append(pos)
    if not rows:
        return set(), {}

    levels = {(x, y): z for x, y, z, _ in tiles}
    covered, banks, links = set(), {}, {}
    for (piece, line), positions in rows.items():
        def at(n, lane=0):
            return (line + lane, n) if piece in VERTICAL_BRIDGES else (n, line + lane)

        start = None
        for pos in sorted(positions):
            p = at(pos)
            z = levels[p]
            if at(pos, -3) not in levels or at(pos, 2) not in levels:
                raise ValueError(f"high bridge outside the map at {p}")
            # Set_Under_Bridge touches three traffic lanes and a rear edge.
            for lane in range(-2, 2):
                cell = at(pos, lane)
                if levels.get(cell) != z or cell in covered or (lane and cell in spans):
                    raise ValueError(f"inconsistent high bridge at {p}")
                covered.add(cell)
            if start is None:
                start, height, count = pos - 1, z, 0
                if levels.get(at(start)) != z + 4:
                    raise ValueError(f"missing high bridge head at {at(start)}")
            if z != height:
                raise ValueError(f"uneven high bridge at {p}")
            count += 1
            if levels.get(at(pos + 1)) != z + 4:
                continue
            a, b = at(start), at(pos + 1)
            for bank in (a, b):
                if bank in spans or banks.setdefault(bank, piece) != piece:
                    raise ValueError(f"overlapping bridge heads at {bank}")
            # Leave a broken road disconnected without sealing the valley.
            if count == pos - start:
                links.setdefault(a, []).append(b)
                links.setdefault(b, []).append(a)
            start = None
        if start is not None:
            raise ValueError(f"missing high bridge head at {at(pos + 1)}")
    if not covered.isdisjoint(banks):
        raise ValueError("overlapping high bridges")
    if heads is not None:
        heads.update(banks)
    return covered.union(banks), links


def high_bridge_art(wood=False):
    # The game draws a full cross-section for each centre overlay.
    # Bridge height is four 15-pixel levels. The renderer already offsets
    # the image centre up by 16 pixels (31 in the other orientation).
    width, height = 136, 168
    images = []
    for number in range(18):
        vertical, state = divmod(number, 9)
        missing_end = state == (7 if vertical else 8)
        frame = bytearray(width * height)
        for y in range(height):
            for x in range(width):
                a = x - width//2
                b = y - height//2 + (29 if vertical else 44)
                u, v = a + 2*b + 1, -a + 2*b
                if vertical:
                    u, v = v, u
                if not (-30 <= u < 30 and -90 <= v < 90):
                    continue
                if state >= 7 and missing_end == (u > (v*7) % 11 - 6):
                    continue
                color = 10 + (u//9 + v//24 + state) % 2
                if wood:
                    color = (35 if abs(v) in (35, 36, 37) else
                             33 if u % 10 == 0 else 10 + (u//10 + state) % 2)
                if abs(v) >= 83:
                    color = 36 if u % 17 < 4 else 34
                elif abs(v) >= 77:
                    color = 14
                elif not wood and abs(v) <= 2 and abs(u) < 19:
                    color = 43
                if state in (4, 5, 6) and abs(u - (v*11)%19 + 10) < 3:
                    color = 33
                if u >= 28 or v >= 88:
                    for depth in range(1, 10):
                        brace = abs(u % 28 - 14) // 2 == depth - 2
                        frame[(y + depth)*width + x] = 35 if depth < 4 or brace else 32
                frame[y*width+x] = color
        images.append(frame)
    return shapes(width, height, images + [bytes(width*height)] * 18)


def bridge_rules(root, spans, prefix="Stone"):
    # Keep all states so the engine can change individual spans at runtime.
    rules = []
    artwork = {}
    for piece in range(74, 102):
        vertical = 83 <= piece <= 91 or 96 <= piece <= 99 or piece == 101
        damaged = 78 <= piece <= 82 or 87 <= piece <= 91 or piece in (93, 95, 97, 99)
        broken = piece >= 100
        key = vertical, damaged, broken
        if key not in artwork:
            name = f"DECK{len(artwork)}"
            artwork[key] = name
            (root / f"{name}.SHP").write_bytes(deck(*key))
        land = "Water" if broken else "Road"
        rules.append(f"[Stone{piece}]\nImage={artwork[key]}\nLand={land}\nDrawFlat=yes\nNoUseTileLandType=yes\n")
    if any(piece in (24, 25) for piece, _ in spans.values()):
        (root / "VIADUCT.SHP").write_bytes(high_bridge_art())
        for piece in (24, 25):
            rules.append(f"[{prefix}{piece}]\nImage=VIADUCT\nLand=Road\nDrawFlat=no\nNoUseTileLandType=no\n")
    if wood_bridges(spans):
        (root / "TRUSS.SHP").write_bytes(high_bridge_art(wood=True))
        for piece in WOOD_BRIDGES:
            rules.append(f"[Stone{piece}]\nImage=TRUSS\nLand=Road\nDrawFlat=no\nNoUseTileLandType=no\n")
    return "".join(rules)
