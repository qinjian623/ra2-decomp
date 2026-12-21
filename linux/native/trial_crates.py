# SPDX-License-Identifier: GPL-3.0-or-later
"""Crate overlays and pickup animations for generated base battles."""
from mission_art import shapes
from mission_test import register_animation, to_ini
from production_mission_test import Sprite


def box(water):
    frame = Sprite(60, 56)
    if water:
        frame.disk(30, 31, 22, 41)
        frame.disk(30, 31, 20, 42)
        frame.block(0, 1, 5, 5, 0, 4, 42, 35, 36)
    # The yellow bands and dark corners remain visible on ore and roads.
    frame.block(0, 0, 4, 4, 2, 12, 44, 32, 35)
    frame.block(0, 0, 4, 4, 12, 3, 43, 36, 37)
    for y in range(-7, 8):
        for x in range(-14, 15):
            a, b = x + y * 2, x - y * 2
            if abs(a) > 15 or abs(b) > 15:
                continue
            if 6 <= abs(a) <= 9 or 6 <= abs(b) <= 9:
                frame.fill(30 + x, 21 + y, 1, 1, 38)
    for x in (22, 38):
        frame.fill(x - 1, 25, 3, 12, 44)
        frame.fill(x, 25, 1, 10, 38)
    frame.fill(29, 29, 3, 4, 8)
    shadow = Sprite(60, 56)
    shadow.disk(31, 34, 15, 1)
    return shapes(60, 56, [frame.pixels, shadow.pixels])


# The engine rolls a weighted reward at collection. The last field is
# the minimum amount of money, a stat multiplier or a promotion count.
REWARDS = (
    ("Money", "GRCASH", 40, "500", 43, ("01110", "10001", "10111", "10101", "10001", "01110")),
    ("HealBase", "GRMED", 12, "0", 39, ("00100", "00100", "11111", "11111", "00100", "00100")),
    ("Veteran", "GRVET", 12, "1", 43, ("00100", "01110", "11011", "00100", "01110", "11011")),
    ("Armor", "GRARM", 12, "150%", 42, ("11111", "10001", "10101", "10001", "01010", "00100")),
    ("Speed", "GRRUN", 12, "140%", 42, ("10010", "01001", "10100", "10100", "01001", "10010")),
    ("Firepower", "GRSHOT", 12, "150%", 44, ("00011", "00111", "01110", "01100", "10010", "01000")),
)


def badge(color, pixels):
    frames = []
    for i in range(16):
        frame = Sprite(48, 64)
        top = 26 - i
        for outline in (1, 0):
            for row, line in enumerate(pixels):
                for col, ch in enumerate(line):
                    if ch == "1":
                        frame.fill(17 + 3 * col - outline, top + 3 * row - outline,
                                   3 + 2 * outline, 3 + 2 * outline, 8 if outline else color)
        frames.append(frame.pixels)
    return shapes(48, 64, frames + [bytes(48 * 64)] * len(frames))


def install(root, players):
    path = root / "rulesmd.ini"
    rules = path.read_text(encoding="ascii")
    rules = rules.replace("[MultiplayerDialogSettings]\n", "[MultiplayerDialogSettings]\nCrates=yes\n", 1)
    sounds = ("Money", "Speed", "Fire", "Armour", "Unit", "Promote")
    rules = rules.replace("[AudioVisual]\n", "[AudioVisual]\n" +
                          "".join(f"Crate{key}Sound=Signal\n" for key in sounds), 1)
    # Match the original indices for wood, steel and floating crates.
    # Pile24 and the following entries remain available for bridges and ore.
    rules += f"""
[CrateRules]
WoodCrateImg=Pile20
CrateImg=Pile21
WaterCrateImg=Pile23
CrateMinimum={max(5, 2 * players)}
CrateMaximum=32
CrateRegen=1
CrateRadius=2.5
HealCrateSound=Signal
[Pile20]
Image=GRBOX
Land=Clear
Crate=yes
[Pile21]
Image=GRBOX
Land=Clear
Crate=yes
[Pile23]
Image=GRBUOY
Land=Water
Crate=yes
[Powerups]
"""
    (root / "GRBOX.SHP").write_bytes(box(False))
    (root / "GRBUOY.SHP").write_bytes(box(True))
    art = ""
    for key, name, weight, argument, color, glyph in REWARDS:
        rules += f"{key}={weight},{name},yes,{argument}\n"
        art += f"\n[{name}]\nNormalized=no\nRate=600\nLoopStart=0\nLoopEnd=15\nLoopCount=1\nSurface=yes\n"
        (root / (name + ".SHP")).write_bytes(badge(color, glyph))
    for _, name, *_ in REWARDS:
        rules = register_animation(rules, name)
    with (root / "artmd.ini").open("ab") as dest:
        dest.write(to_ini(art))
    path.write_bytes(to_ini(rules))
