# SPDX-License-Identifier: GPL-3.0-or-later
"""Neutral bridge workshop, drawn in the trial's indexed palette."""
from mission_art import shapes
from production_mission_test import Sprite
from trial_overlays import HIGH_BRIDGES, VERTICAL_BRIDGES


def _frame(damaged):
    image = Sprite(60, 136)
    box = image.block
    # One cell is a 15 by 15 square in the workshop's floor coordinates.
    box(1, 1, 13, 13, 0, 3, 35, 32, 33)
    box(2, 2, 11, 11, 3, 16, 36, 34 if damaged else 41, 33 if damaged else 40)
    # Left rolling shutter, right window and an amber light over the door.
    box(4, 13, 7, 1, 3, 12, 35, 32, 33)
    for z in range(4, 14, 3):
        if not damaged or z < 9:
            box(5, 13, 5, 1, z, 2, 36, 35, 34)
    for y in (4, 8):
        box(13, y, 1, 3, 9, 6, 35, 33, 32 if damaged else 42)
        box(13, y, 1, 3, 8, 1, 36, 34, 35)
    box(6, 13, 3, 1, 16, 2, 36, 34 if damaged else 43, 44)
    box(1, 1, 13, 13, 19, 2, 35, 44, 43 if not damaged else 34)
    box(2, 2, 11, 11, 21, 2, 34 if damaged else 36, 33, 34)

    # A round enamel sign on twin steel supports. The wrench faces up
    # and right, with an open jaw at one end and a ring at the other.
    for x in (23, 34):
        image.fill(x, 46, 3, 14, 32)
        image.fill(x, 46, 1, 13, 35)
    for y in range(-14, 15):
        for x in range(-14, 15):
            radius = x*x + y*y
            if radius > 196:
                continue
            ink = 32 if radius > 169 else 43 if x+y < 0 else 44
            if radius <= 121:
                ink = 40 if not damaged else 33
                grip = (x+5)**2 + (y-5)**2
                head = (x-4)**2 + (y+4)**2
                if (3 <= grip <= 11 or (-7 <= x-y <= 7 and abs(x+y) <= 2)
                        or (head <= 20 and (x-y < 8 or abs(x+y) > 3))):
                    ink = 36 if damaged else 39
            if damaged and x >= 7 and y in (x-6, x-5):
                ink = 32
            image.pixels[(41+y)*image.w + 30+x] = ink
    return image.pixels


def repair_huts(objects, land, taken, spans, heads):
    """Use the same 5x5 search area as MapClass::Can_Repair_Bridge."""
    nearby = {pos for pos, (kind, _) in spans.items() if kind not in HIGH_BRIDGES}
    # High approaches are five tiles wide (three lanes and two verges).
    # The generated map stores only the centre. Mirror Find_Bridge_Approach.
    for (x, y), kind in heads.items():
        for d in range(-2, 3):
            nearby.add((x+d, y) if kind in VERTICAL_BRIDGES else (x, y+d))
    accepted = {}
    for kind, x, y, strength, _ in sorted(objects, key=lambda item: item[:4], reverse=True):
        p = x, y
        if (kind == 6 and 0 < strength <= 256 and p in land and
                p not in taken and p not in accepted and p not in spans and
                any((i, j) in nearby for i in range(x-2, x+3) for j in range(y-2, y+3))):
            accepted[p] = strength
    return [(x, y, strength) for (x, y), strength in accepted.items()]


def install_hut(root, rules):
    """Return the updated rules and the art to append once per trial."""
    from trial_civilians import register_building

    if "[RepairHut]\n" in rules:
        return rules, ""
    shadow = Sprite(60, 136)
    shadow.block(1, 2, 13, 12, 0, 0, 1)
    shadow.disk(46, 84, 12, 1)
    frames = [_frame(False), _frame(True), shadow.pixels, shadow.pixels]
    (root / "FIXHUT.SHP").write_bytes(shapes(shadow.w, shadow.h, frames))
    # Keep the standard infantry and building weapons. Only the scout's
    # weapon can destroy bridges, and only on maps with active repair huts.
    rules = rules.replace("[MultiplayerDialogSettings]\n",
                          "[MultiplayerDialogSettings]\nBridgeDestruction=yes\n", 1)
    rules = rules.replace("[CombatDamage]\n", "[CombatDamage]\nBridgeStrength=15\n", 1)
    rules = rules.replace("[Warheads]\n0=TestImpact\n",
                          "[Warheads]\n0=TestImpact\n1=BridgeImpact\n", 1)
    start = rules.index("[Probe]\n")
    end = rules.index("[", start + 1)
    scout = rules[start:end].replace("Primary=ProbeBeam", "Primary=BridgeBeam")
    rules = rules[:start] + scout + rules[end:]
    for section, new_name in (("ProbeBeam", "BridgeBeam"), ("TestImpact", "BridgeImpact")):
        start = rules.index(f"[{section}]\n")
        end = rules.index("[", start + 1)
        rules += rules[start:end].replace(f"[{section}]", f"[{new_name}]").replace(
            "Warhead=TestImpact", "Warhead=BridgeImpact").replace("Wall=no", "Wall=yes")
    rules = register_building(rules, "RepairHut")
    rules += """[RepairHut]
Name=RepairHut
UIName=Name:RepairHut
Image=FIXHUT
Strength=400
Armor=wood
TechLevel=-1
Owner=Neutral
Cost=0
Power=0
Powered=no
Sight=1
AIBuildThis=no
BridgeRepairHut=yes
Repairable=yes
ClickRepairable=no
Capturable=no
CanBeOccupied=no
Immune=yes
CanC4=no
Bombable=no
Insignificant=yes
Unsellable=yes
BaseNormal=no
EligibileForAllyBuilding=no
"""
    art = """[FIXHUT]
Foundation=1x1
Height=2
NewTheater=no
ZShapePointMove=24,0
"""
    return rules, art
