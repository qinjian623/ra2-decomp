# SPDX-License-Identifier: GPL-3.0-or-later
"""A powered watchtower for the generated factory and base missions."""
from mission_art import shapes
from mission_test import to_ini
from production_mission_test import Sprite
from trial_civilians import register_building
from trial_sidebar import write_icons


def watchtower():
    body = Sprite(120, 144)
    shadow = Sprite(body.w, body.h)
    shadow.block(1, 2, 28, 27, 0, 0, 1)
    box = body.block
    box(1, 1, 28, 28, 0, 4, 34, 32, 33)
    box(2, 2, 26, 26, 4, 2, 35, 22, 26)
    for x in (3, 23):
        for y in (3, 23):
            box(x, y, 4, 4, 6, 2, 33, 32, 34)
            box(x + 1, y + 1, 2, 2, 8, 1, 43)
    stages = [bytes(body.pixels)]

    # Stepped concrete foot and a narrow shaft with house-colour stripes.
    for step in range(5):
        size = 20 - 2 * step
        box(5 + step, 5 + step, size, size, 6 + 3 * step, 3, 36, 33, 35)
    box(9, 9, 12, 12, 21, 22, 35, 34, 36)
    for edge in (10, 18):
        box(edge, 21, 2, 1, 21, 22, 27, 22, 19)
        box(21, edge, 1, 2, 21, 22, 27, 19, 27)
    stages.append(bytes(body.pixels))

    box(5, 5, 20, 20, 43, 4, 35, 32, 33)
    box(6, 6, 18, 18, 47, 7, 34, 40, 41)
    for n in (7, 13, 19):
        box(n, 24, 4, 1, 49, 2, 41, 41, 40)
        box(24, n, 1, 4, 49, 2, 42, 40, 42)
    box(5, 5, 20, 20, 54, 3, 36, 23, 28)
    stages.append(bytes(body.pixels))

    # The stationary emitter fires in all directions. Its centre matches
    # PrimaryFirePixelOffset relative to the top corner of the foundation.
    cx, cy = body.w // 2, body.h // 2 - 38
    for dy in range(10, -1, -1):
        body.disk(cx, cy + dy, 15, 32 if dy > 4 else 35)
    body.disk(cx, cy, 15, 37)
    body.disk(cx, cy, 13, 40)
    body.disk(cx, cy, 10, 42)
    body.disk(cx, cy - 2, 6, 39)
    complete = bytes(body.pixels)
    stages.append(complete)

    body.disk(cx, cy, 13, 32)
    body.disk(cx, cy, 7, 44)
    for n in (7, 13):
        box(n, 24, 4, 1, 48, 5, 33, 32, 32)
    damaged = bytes(body.pixels)
    shadows = [shadow.pixels] * len(stages)
    return (shapes(body.w, body.h, [complete, damaged] * 2 + shadows),
            shapes(body.w, body.h, stages + shadows))


def defenses(root):
    # Run after the aircraft extension, which turns the scouts' TestBolt
    # into an anti-air projectile. WatchBolt only targets land and surface craft.
    # BuildCat selects the defense queue. Keep IsBaseDefense off so the AI
    # rebuilds a lost tower from its regular plan, without wall/defense nodes.
    path = root / "rulesmd.ini"
    rules = register_building(path.read_text(encoding="ascii"), "Watch")
    rules += """[Watch]
Name=Watch
UIName=Name:Watch
Image=WATCH
Strength=400
Armor=wood
TechLevel=1
Owner=TeamA,TeamB
Cost=200
Adjacent=5
BuildCat=Combat
IsBaseDefense=no
AIBuildThis=yes
Power=-20
Powered=yes
PoweredSpecial=yes
Sight=8
Turret=no
Primary=WatchGun
VoiceSelect=Signal
VoiceAttack=Target
DieSound=Break
[WatchGun]
Report=Pulse
Damage=24
ROF=20
Range=8
Speed=60
Projectile=WatchBolt
Warhead=TestImpact
OmniFire=yes
IsLaser=yes
LaserDuration=5
LaserInnerColor=200,255,248
LaserOuterColor=30,190,170
[WatchBolt]
Image=none
Inviso=yes
Arcing=no
AG=yes
AA=no
"""
    path.write_bytes(to_ini(rules))
    with (root / "artmd.ini").open("ab") as art:
        art.write(to_ini("""[WATCH]
Foundation=2x2
Height=2
Remapable=yes
NewTheater=no
Cameo=WATCHIC
Buildup=WATCHUP
ZShapePointMove=24,0
PrimaryFirePixelOffset=0,-38
"""))
    image, construction = watchtower()
    (root / "WATCH.SHP").write_bytes(image)
    (root / "WATCHUP.SHP").write_bytes(construction)
    write_icons(root, [("WATCH", "WATCHIC")])
