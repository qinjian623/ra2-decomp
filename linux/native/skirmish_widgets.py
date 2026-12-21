# SPDX-License-Identifier: GPL-3.0-or-later
"""Draw the small, generated menu skin for the offline base battle dialog."""
from struct import pack_into

from mission_art import shapes


# Keep the other entries of the generated SHELL palettes unchanged. The PCX
# loader needs eight-bit channels, the SHP converter reads six-bit channels.
INK, BASE, PANEL, STRIPE, EDGE, BUTTON, ACTIVE, RULE, CYAN, LIGHT, GOLD = (
    65, 66, 67, 68, 69, 71, 72, 75, 78, 80, 84)
COLORS = {
    INK: 0x08141e, BASE: 0x0e202d, PANEL: 0x122a3a, STRIPE: 0x183549,
    EDGE: 0x21465b, BUTTON: 0x214f67, ACTIVE: 0x196171, RULE: 0x527e94,
    CYAN: 0x50d2df, LIGHT: 0xc4eded, GOLD: 0xffdf58,
}


def palette(pcx):
    data = bytearray(768) if pcx else bytearray(range(64)) * 12
    for index, color in COLORS.items():
        rgb = color.to_bytes(3, "big")
        data[index * 3:index * 3 + 3] = rgb if pcx else bytes(v >> 2 for v in rgb)
    return bytes(data)


def canvas(w, h, color):
    return [bytearray([color]) * w for _ in range(h)]


def frame(rows, offset, top, bottom):
    left, right = offset, len(rows[0]) - 1 - offset
    base = len(rows) - 1 - offset
    rows[offset][left:right + 1] = bytes([top]) * (right - left + 1)
    rows[base][left:right + 1] = bytes([bottom]) * (right - left + 1)
    for y in range(offset + 1, base):
        rows[y][left], rows[y][right] = top, bottom


def pcx(rows):
    # SurfaceCacheClass::CachePCX expects an indexed file. All our pixels
    # are below the PCX run marker so each is a literal in the RLE stream.
    w, h = len(rows[0]), len(rows)
    assert not w % 2 and all(len(row) == w and max(row) < 0xc0 for row in rows)
    header = bytearray(128)
    pack_into("<4B6H", header, 0, 10, 5, 1, 8, 0, 0, w - 1, h - 1, 72, 72)
    pack_into("<BHH", header, 65, 1, w, 1)
    return bytes(header) + b"".join(rows) + b"\x0c" + palette(True)


def checkbox(checked):
    rows = canvas(18, 18, ACTIVE if checked else INK)
    frame(rows, 0, LIGHT if checked else RULE, CYAN if checked else RULE)
    frame(rows, 1, CYAN if checked else EDGE, EDGE)
    if checked:
        for x in range(3, 15):
            y = 12 - abs(x - 7)
            for dy in (-1, 0, 1):
                rows[y + dy][x] = GOLD
    return pcx(rows)


def arrow(up, pressed, dim):
    rows = canvas(18, 20, PANEL if dim else ACTIVE if pressed else STRIPE)
    frame(rows, 0, INK if pressed else RULE, RULE if pressed else INK)
    for i in range(5):
        y = 7 + (4 - i if up else i) + pressed
        rows[y][4 + i:14 - i] = bytes([RULE if dim else LIGHT]) * (10 - 2 * i)
    return pcx(rows)


def controls(root):
    for checked, names in (
        (True, ("cce_i", "cce_il", "ccd_i")),
        (False, ("cue_i", "cce_ir", "cud_i")),
    ):
        for name in names:
            (root / f"{name}.pcx").write_bytes(checkbox(checked))
    for dim in (False, True):
        for up, direction in ((True, "up"), (False, "dn")):
            for pressed, state in ((True, "p"), (False, "r")):
                name = ("g" if dim else "") + direction + "arrow" + state
                (root / f"{name}.pcx").write_bytes(arrow(up, pressed, dim))

    # TrackBarHandler paints the value and the beveled border itself. It
    # needs all three sections of the number field before drawing anything.
    grip = canvas(12, 20, ACTIVE)
    frame(grip, 0, LIGHT, INK)
    frame(grip, 1, CYAN, RULE)
    for row in grip[5:15]:
        row[4] = row[7] = LIGHT
    (root / "trakgrip.pcx").write_bytes(pcx(grip))
    for suffix in ("l", "m", "r"):
        value = canvas(4, 22, INK)
        if suffix != "m":
            for row in value:
                row[0 if suffix == "l" else -1] = EDGE
        (root / f"trof{suffix}.pcx").write_bytes(pcx(value))


def panel(w, h):
    # The screen is painted *after* the side bar. Leave its 164 pixels
    # untouched. Both the seat list and the map picker use this background.
    rows = canvas(w, h, BASE)
    for y in range(16, h - 48):
        rows[y][24:w - 24] = bytes([PANEL]) * (w - 48)
        rows[y][23] = rows[y][w - 24] = STRIPE
    for y in (15, h - 48):
        rows[y][23:w - 23] = bytes([EDGE]) * (w - 46)
        rows[y][23:60] = bytes([RULE]) * 37
    for row in rows:
        row[-1] = INK
    for y in range(21, 42):
        rows[y][23:26] = bytes([CYAN]) * 3
    return b"".join(rows)


def band(height):
    rows = canvas(164, height, STRIPE)
    for row in rows:
        row[0], row[1], row[2], row[-1] = RULE, BASE, PANEL, INK
    return rows


def button(height, index):
    # OwnerDrawButtonHandler uses frames 2, 3 and 4 for ordinary, hover
    # and pressed. The title screen fills spare button slots with frame 10.
    rows = band(height)
    if index == 10:
        return b"".join(rows)
    hot, pressed = index == 3, index == 4
    color = BASE if pressed else ACTIVE if hot else BUTTON
    for y in range(3, height - 3):
        rows[y][7:159] = bytes([color]) * 152
        rows[y][7:10] = bytes([GOLD if pressed else CYAN if hot else RULE]) * 3
        rows[y][158] = INK if not hot else CYAN
    rows[3][7:159] = bytes([INK if pressed else LIGHT if hot else RULE]) * 152
    rows[-4][7:159] = bytes([CYAN if pressed else INK]) * 152
    return b"".join(rows)


def widgets(root):
    """Use only in the generated skirmish folder, after engine_skirmish.install."""
    controls(root)
    for name in ("SHELL", "SHELL2", "SDBTNANM", "MAINBTTN"):
        (root / f"{name}.PAL").write_bytes(palette(False))

    for name, w, h in (("MNSCRNL", 636, 600), ("MNSCRNS", 476, 480)):
        (root / f"{name}.SHP").write_bytes(shapes(w, h, [panel(w, h)]))

    for name, h in (("SDTP", 156), ("SDBTNBKGD", 37), ("SDBTM", 30), ("SDWRNTMP", 45)):
        rows = band(h)
        if name == "SDTP":
            rows[24][8:156] = bytes([RULE]) * 148
            rows[25][8:156] = bytes([INK]) * 148
        count = 8 if name == "SDWRNTMP" else 12
        (root / f"{name}.SHP").write_bytes(shapes(164, h, [b"".join(rows)] * count))

    for name, h, count in (("SDBTNANM", 37, 20), ("MNBTTN", 37, 20), ("SDMPBTN", 42, 12)):
        frames = [button(h, i) for i in range(count)]
        (root / f"{name}.SHP").write_bytes(shapes(164, h, frames))

    # MapPreviewClass centers this frame at the projected start, then
    # prints the number with the Yellow scheme.
    pin = canvas(18, 13, INK)
    frame(pin, 0, CYAN, RULE)
    (root / "STARTBUT.SHP").write_bytes(shapes(18, 13, [b"".join(pin)]))
