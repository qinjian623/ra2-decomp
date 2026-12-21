# SPDX-License-Identifier: GPL-3.0-or-later
"""Capture sites for missions with engineers, drawn in the trial palette."""
from mission_art import shapes
from mission_test import to_ini
from production_mission_test import Sprite
from trial_civilians import register_building


_SITES = {
    "Revenue": "ProduceCashStartup=400\nProduceCashAmount=60\nProduceCashDelay=45",
    "Clinic": "InfantryGainSelfHeal=1",
    "Garage": "UnitsGainSelfHeal=1",
}


def _frame(name, damaged):
    body = Sprite(120, 144)
    box = body.block
    # Two cells across, with owner-colour strips on the plinth and eaves.
    box(1, 1, 28, 28, 0, 5, 34, 32, 33)
    box(2, 2, 26, 26, 5, 3, 35, 21, 26)
    height = {"Revenue": 32, "Clinic": 29, "Garage": 26}[name]
    face = 34 if damaged else 37 if name == "Clinic" else 36
    box(5, 5, 20, 20, 8, height - 12, 35, face - 1, face)
    if name == "Garage":
        # Two rolling shutters with amber clearance lights.
        for x in (6, 16):
            box(x, 25, 8, 1, 8, 12, 32, 32, 33)
            if not damaged or x == 16:
                for z in (10, 13, 16, 19):
                    box(x + 1, 25, 6, 1, z, 2, 35, 47, 34)
            box(x + 2, 25, 4, 1, 20, 2, 43, 44, 43)
        for y in (7, 12, 17, 22):
            box(25, y, 1, 2, 8, 13, 35, 33, 34)
    else:
        for i in (6, 10, 17, 21):
            glass = 32 if damaged and i < 14 else 41
            box(i, 25, 3, 1, 14, 6, 40, glass, 40)
            box(25, i, 1, 3, 14, 6, 40, 40, glass)
        box(13, 25, 4, 1, 8, 12, 35, 32, 40)
        box(11, 24, 8, 4, 20, 2, 36, 24, 29)

    box(4, 4, 22, 22, height - 4, 3, 35, 24, 29)
    box(4, 4, 22, 22, height - 1, 1, 35 if damaged else 37, 33, 34)
    box(6, 6, 18, 18, height, 1, 33 if damaged else 34)
    cx, cy = body.w // 2, body.h // 2 + 30 - height
    if name == "Revenue":
        # Offset stacks of gold tokens, each with a dark rim.
        for x, y, count in ((cx - 8, cy - 4, 2 if damaged else 5), (cx + 9, cy + 3, 3)):
            for i in range(count):
                top = y - i * 4
                body.disk(x, top, 12, 32)
                body.disk(x, top - 1, 12, 44)
                body.disk(x, top - 3, 12, 43)
            body.disk(x, top - 3, 8, 44)
            body.disk(x, top - 3, 6, 43)
            body.fill(x - 2, top - 4, 4, 2, 38)
    elif name == "Clinic":
        # A raised teal sign keeps the white medical cross upright.
        box(10, 10, 10, 10, height + 1, 4, 41, 40, 41)
        body.fill(cx - 13, cy - 28, 26, 25, 32)
        body.fill(cx - 12, cy - 27, 24, 23, 40 if damaged else 41)
        light = 36 if damaged else 39
        body.fill(cx - 3, cy - 24, 6, 17, light)
        body.fill(cx - 9, cy - 18, 18, 6, light)
    else:
        # Corrugated roof and an open-ended wrench with a ring handle.
        for y in range(7, 24, 4):
            box(6, y, 18, 1, height + 1, 1, 35, 33, 34)
        steel = 36 if damaged else 38
        box(8, 13, 14, 4, height + 2, 3, steel, 47, 35)
        for x, y in ((cx - 13, cy - 12), (cx + 13, cy + 2)):
            body.disk(x, y + 2, 9, 47)
            body.disk(x, y, 9, steel)
        body.disk(cx - 17, cy - 14, 6, 34)
        body.disk(cx + 13, cy + 2, 4, 34)

    if damaged:
        # A break through the left roof edge and fascia.
        body.disk(cx - 30, cy, 10, 33)
        body.disk(cx - 29, cy + 1, 7, 32)
        for i in range(6):
            body.fill(cx - 31 + i, cy + i * 2, 3, 3, 32)
        body.fill(cx - 34, cy - 1, 4, 2, 44)
        body.fill(cx - 28, cy + 2, 2, 2, 43)
    return body.pixels


def _image(name):
    shadow = Sprite(120, 144)
    shadow.block(1, 2, 28, 27, 0, 0, 1)
    # BuildingClass::Shape_Number selects the next frame below yellow
    # health. The matching shadow frames occupy the second half.
    frames = [_frame(name, damaged) for damaged in (False, True)]
    return shapes(shadow.w, shadow.h, frames * 2 + [shadow.pixels] * 4)


def install(root):
    """Append after optional factories and Watch, before map-specific shelters."""
    path = root / "rulesmd.ini"
    rules = path.read_text(encoding="ascii")
    if all(f"[{name}]\n" in rules for name in _SITES):
        return
    rules = rules.replace("[General]\n", """[General]
SelfHealInfantryFrames=15
SelfHealInfantryAmount=4
SelfHealUnitFrames=15
SelfHealUnitAmount=6
""", 1)
    art = ""
    for name, bonus in _SITES.items():
        # The engine rewrites GA-prefixed art names for the current theater.
        image = "SHOPFIX" if name == "Garage" else name.upper()
        rules = register_building(rules, name)
        rules += f"""[{name}]
Name={name}
UIName=Name:{name}
Image={image}
Strength=400
Armor=wood
TechLevel=-1
Owner=Neutral
Cost=0
Power=0
Sight=6
Powered=no
AIBuildThis=no
Capturable=yes
Repairable=yes
NeedsEngineer=yes
CanBeOccupied=no
Unsellable=yes
ClickRepairable=no
BaseNormal=no
EligibileForAllyBuilding=no
VoiceSelect=Signal
DieSound=Break
{bonus}
"""
        art += f"""[{image}]
Foundation=2x2
Height=2
Remapable=yes
NewTheater=no
ZShapePointMove=24,0
"""
        (root / f"{image}.SHP").write_bytes(_image(name))
    path.write_bytes(to_ini(rules))
    with (root / "artmd.ini").open("ab") as stream:
        stream.write(to_ini(art))
