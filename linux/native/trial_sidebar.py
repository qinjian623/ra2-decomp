# SPDX-License-Identifier: GPL-3.0-or-later
"""Original, generated button sheets for the engine sidebar in the factory trial."""
from struct import unpack_from

from mission_art import palette, shapes


def button(w, h):
    # ShapeButtonClass selects an idle, active, disabled or flashing frame.
    frames = []
    for border, face in ((35, 34), (42, 40), (34, 33), (43, 34), (43, 40)):
        image = bytearray([border] * (w * h))
        for y in range(2, h - 1):
            image[y * w + 1:(y + 1) * w - 1] = bytes([face]) * (w - 2)
        frames.append(image)
    return shapes(w, h, frames)


def controls(side):
    for name, w, h in (("SELL", 60, 24), ("REPAIR", 60, 24), ("R-DN", 40, 24), ("R-UP", 40, 24),
                       ("DIPLOBTN", 67, 22), ("OPTBTN", 67, 22)):
        side[f"{name}.SHP"] = button(w, h)
    for i in range(4):
        side[f"TAB{i:02}.SHP"] = button(28, 25)
    for name, h in (("SIDE1", 69), ("SIDE2", 50), ("SIDE3", 34), ("ADDON", 39), ("TOP", 142)):
        side[f"{name}.SHP"] = shapes(160, h, [bytes([32]) * (160 * h)])
    side["SIDEBAR.PAL"] = palette()
    side["POWERP.SHP"] = shapes(10, 3, [bytes([n]) * 20 + bytes([32]) * 10 for n in (34, 42, 43, 44, 39)])
    del side["DARKEN.SHP"]  # Loaded from CONQMD.MIX before the side artwork.
    # Original production progress runs from frame 1 to 54.
    frames = []
    for n in range(55):
        fill = 60 * n // 54
        frames.append(bytes(60 * 33) + (bytes([42]) * fill + bytes([32]) * (60 - fill)) * 3 + bytes(60 * 12))
    side["GCLOCK2.SHP"] = shapes(60, 48, frames)


def placement():
    # The flat trial uses frame 0 for legal cells, 1 for a copied foundation,
    # and 2 for a blocked cell. Leave the underlying terrain visible.
    frames = []
    for color in (42, 43, 31):
        image = bytearray(60 * 30)
        for y in range(30):
            for x in range(60):
                distance = abs(2 * x - 59) + 2 * abs(2 * y - 29)
                if distance < 60 and (distance >= 51 or (x + 2 * y) % 10 < 3):
                    image[y * 60 + x] = color
        frames.append(image)
    return shapes(60, 30, frames)


def icons(root, engineers=False):
    (root / "CAMEO.PAL").write_bytes(palette())
    items = [("HUB", "HUBIC"), ("POST", "POSTIC"), ("WORKS", "WORKSIC"),
             ("PLANT", "PLANTIC"), ("POWER", "POWERIC"), ("WALKER", "MANICON"),
             ("PROBE", "CARICON"), ("MINE", "OREICON")]
    if engineers:
        items.append(("FIXER", "FIXICON"))
    if (root / "PAD.SHP").exists():
        items.append(("PAD", "PADIC"))
    if (root / "DOCK.SHP").exists():
        items.extend([("DOCK", "DOCKIC"), ("LAUNCH", "BOATIC"), ("FERRY", "FERRYIC")])
    write_icons(root, items)


def write_icons(root, items):
    # Optional buildings may be added after the main sidebar is generated.
    for name, icon in items:
        # Scale the first raw frame of our generated SHP onto a 60x48 cameo.
        source = (root / f"{name}.SHP").read_bytes()
        w, h, count = unpack_from("<3H", source, 2)
        start = 8 + count * 24
        pixels = source[start:start + w * h]
        x_range = [i % w for i, c in enumerate(pixels) if c]
        y_range = [i // w for i, c in enumerate(pixels) if c]
        left, top = min(x_range), min(y_range)
        width, height = max(x_range) - left + 1, max(y_range) - top + 1
        scale = max(width / 55, height / 29)
        image = bytearray([34] * (60 * 36) + [33] * (60 * 12))
        for y in range(31):
            for x in range(58):
                u = int((x - 29) * scale + width / 2)
                v = int((y - 15) * scale + height / 2)
                if 0 <= u < width and 0 <= v < height:
                    c = pixels[(top + v) * w + left + u]
                    if c:
                        image[(y + 1) * 60 + x + 1] = c
        (root / f"{icon}.SHP").write_bytes(shapes(60, 48, [image, bytes(60 * 48)]))
