# SPDX-License-Identifier: GPL-3.0-or-later
"""Engineers for factory exercises and base battles."""
from math import cos, pi, sin

from mission_art import shapes
from mission_test import raw_shape, to_ini
from production_mission_test import Sprite


def engineer():
    # Helmet, reflector strips and a toolbox carried to the side.
    frames = []
    for d in range(8):
        a = d * pi / 4
        frame = Sprite(26, 46)
        frame.fill(9, 16, 3, 8, 32)
        frame.fill(14, 16, 3, 8, 33)
        frame.fill(8, 9, 10, 9, 27)
        frame.fill(9, 12, 8, 2, 43)
        frame.fill(10, 6, 6, 4, 36)
        frame.disk(13, 5, 5, 43)
        frame.fill(8 + round(sin(a)), 6, 10, 1, 42)
        x, y = round(7 * cos(a)), round(4 * sin(a))
        frame.fill(11 + x, 14 + y, 4, 2, 36)
        frame.fill(9 + x, 15 + y, 8, 5, 33)
        frame.fill(12 + x, 16 + y, 2, 2, 43)
        frames.append(frame.pixels)
    shadow = Sprite(26, 46)
    shadow.disk(14, 24, 6, 1)
    return shapes(26, 46, frames + [shadow.pixels] * 8)


def engineer_fixtures(root, battle=False):
    path = root / "rulesmd.ini"
    rules = path.read_text()
    rules = rules.replace("[General]\n", "[General]\nEngineer=Fixer\nEngineerCaptureLevel=1.0\n")
    rules = rules.replace("0=Walker\n", "0=Walker\n1=Fixer\n")
    sites = ("Works", "Power")
    if battle:
        sites += ("Hub", "Post", "Plant", "Pad")
    for name in sites:
        rules = rules.replace(f"[{name}]\n", f"[{name}]\nRepairable=yes\nCapturable=yes\n")
    rules += """[Fixer]
Name=Fixer
Image=FIXER
VoiceSelect=Signal
VoiceMove=Move
VoiceCapture=Target
DieSound=Down
Strength=80
Owner=TeamA,TeamB
TechLevel=1
Prerequisite=Post
Locomotor={4A582744-9839-11D1-B709-00A024DDAFD1}
SpeedType=Foot
MovementZone=Infantry
Speed=5
Sight=6
Cost=120
Armor=none
Category=Soldier
Engineer=yes
"""
    path.write_bytes(to_ini(rules))
    path = root / "artmd.ini"
    path.write_bytes(path.read_bytes() + to_ini("""[FIXER]
Sequence=Steps
Cameo=FIXICON
Remapable=yes
"""))
    (root / "FIXER.SHP").write_bytes(engineer())
    (root / "FIXICON.SHP").write_bytes(raw_shape(60, 48, 2, 24))
    if battle:
        return
    path = root / "mission.map"
    mission = path.read_bytes().replace(b"Name=Factory test", b"Name=Engineer trial")
    path.write_bytes(mission.replace(b"[Houses]", to_ini("""1=Home,Power,128,13,15,0,None,0,0,1,0,0,None,None,None,0,0
2=Away,Works,256,19,17,0,None,0,0,1,0,0,None,None,None,0,0
3=Neutral,Power,256,16,22,0,None,0,0,1,0,0,None,None,None,0,0
[Houses]""")))
