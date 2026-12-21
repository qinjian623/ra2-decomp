# SPDX-License-Identifier: GPL-3.0-or-later
"""A small generated harbour for the original engine's naval orders."""
from math import cos, pi, sin
from struct import pack

from mission_test import raw_shape, register_animation, to_ini
from map_view_test import block
from mission_art import shapes
from production_mission_test import Sprite, production_fixtures
from skirmish_map import terrain
from tiles_test import record, tmp


def patrol_boat():
    frames = []
    for d in range(8):
        a = d * pi / 4
        boat = Sprite(62, 48)
        for y in range(48):
            for x in range(62):
                # Build from the waterline upward so the deck and bridge
                # obscure the appropriate parts of the hull in each facing.
                for z in range(13):
                    f = (x - 31) * sin(a) - 2 * (y - 24 + z) * cos(a)
                    b = abs((x - 31) * cos(a) + 2 * (y - 24 + z) * sin(a))
                    if -21 < f < 24 and b < min(9, (24 - f) * .55):
                        if z < 4:
                            color = (41, 32, 33, 23)[z]
                        elif z == 4:
                            color = 36 if b < 7 else 35
                        elif -11 < f < 1 and b < 5:
                            color = 27 if z > 10 else 34 if z == 9 else 38
                        elif 7 < f < 13 and b < 4 and z < 8:
                            color = 33
                        elif 12 < f < 21 and b < 1.6 and z == 7:
                            color = 32
                        else:
                            continue
                        boat.pixels[y * 62 + x] = color
        frames.append(boat.pixels)
    return shapes(62, 48, frames + [bytes(62 * 48)] * 8)


def hovercraft():
    # A broad rubber skirt, recessed deck, twin engines and a side cabin.
    frames, shadows = [], []
    for d in range(8):
        a = d * pi / 4
        hull, shadow = Sprite(62, 48), Sprite(62, 48)
        for y in range(48):
            for x in range(62):
                for z in range(13):
                    f = (x - 31) * sin(a) - 2 * (y - 24 + z) * cos(a)
                    b = (x - 31) * cos(a) + 2 * (y - 24 + z) * sin(a)
                    if abs(f) > 21 or abs(b) > 13 or abs(f) + abs(b) > 30:
                        continue
                    if z == 0:
                        shadow.pixels[y * 62 + x] = 1
                    if z < 5:
                        color = (32, 32, 33, 34, 43)[z]
                    elif z == 5:
                        color = 26 if abs(b) > 9 else 35 if int(f) % 6 else 36
                    elif -17 < f < -9 and 4 < abs(b) < 10:
                        color = 33 if z < 11 else 23 if z == 11 else 36
                    elif -4 < f < 8 and 5 < b < 11:
                        color = 37 if z > 10 else 41 if z > 8 else 26
                    else:
                        continue
                    hull.pixels[y * 62 + x] = color
        frames.append(hull.pixels)
        shadows.append(shadow.pixels)
    return shapes(62, 48, frames + shadows)


def yard():
    quay = Sprite(180, 176)
    for y in (2, 35):
        quay.block(1, y, 42, 8, 0, 5, 35, 32, 33)
        for x in range(5, 42, 8):
            quay.block(x, y + 2, 2, 3, 5, 4, 43)
    quay.block(1, 10, 15, 25, 0, 5, 36, 32, 33)
    base = bytes(quay.pixels)
    quay.block(2, 11, 13, 23, 5, 13, 24)
    quay.block(1, 10, 15, 25, 18, 4, 29)
    quay.block(4, 13, 9, 19, 22, 3, 35)
    for x in (17, 29):
        for y in (4, 37):
            quay.block(x, y, 3, 4, 6, 23, 33, 34, 41)
        quay.block(x, 3, 3, 39, 29, 4, 43)
    full = bytes(quay.pixels)
    shadow = [bytes(quay.w * quay.h)] * 4
    return (shapes(quay.w, quay.h, [full] * 4 + shadow),
            shapes(quay.w, quay.h, [base, base, full, full] + shadow))


def ripples():
    frames = []
    for step in range(7):
        wave = Sprite(52, 30)
        for i in range(80):
            if (i * 3 + step) % 9 > 5 - step // 2:
                continue
            angle = i * pi / 40
            radius = 9 + step * 2 + (i * i) % 4
            wave.fill(round(25 + radius * cos(angle)), round(14 + radius * sin(angle) / 2),
                      2, 1, 37 if step < 4 else 47)
        frames.append(wave.pixels)
    return shapes(52, 30, frames)


def water(root, *, sea=None, shared=False):
    if shared:
        # Flat water is tile 30 in the common campaign theater.
        cells = b"".join(pack("<HHIBBB", x, y, 30, 0, 0, 0) for x, y in sorted(sea))
        return terrain(block(cells + bytes(4)))
    # TileType 9 is water. Paint a narrow band of foam where the sea
    # meets land and break up the repeating wave pattern between cells.
    colors = bytearray((root / "Isotem.pal").read_bytes())
    shades = ((22, 61, 93), (22, 73, 104), (25, 82, 114), (26, 87, 119), (34, 98, 126),
              (43, 110, 136), (60, 134, 148), (78, 155, 161), (123, 185, 177), (191, 220, 198))
    for i, color in enumerate(shades):
        colors[144 + 3 * i:147 + 3 * i] = bytes(c // 4 for c in color)
    (root / "Isotem.pal").write_bytes(colors)
    if sea is None:
        sea = {(x, y) for x in range(19, 31) for y in range(12, 23)
               if 32 <= x + y <= 50 and -2 <= x - y <= 16 and not (22 <= x <= 23 and 15 <= y <= 17)}
    cells = bytearray()
    variants = {}
    for x, y in sorted(sea):
        edges = tuple(c not in sea for c in ((x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)))
        key = (edges, (x + 3 * y) % 5)
        if key not in variants:
            number = len(variants) + 3
            variants[key] = number
            texture, depth = bytearray(), bytearray()
            for j in range(29):
                width = 60 - 4 * abs(j - 14)
                for i in range(width):
                    dx = i - width / 2
                    u, v = j + 1 + dx / 2, j + 1 - dx / 2
                    coast = min((d for d, dry in zip((u, 30 - u, v, 30 - v), edges) if dry), default=30)
                    seed = (i * 7753 + j * 3571 + number * 6679) % 199
                    stripe = sin(j * 3 + .12 * dx + sin(.31 * dx + number))
                    if coast < 1.1 + seed / 150:
                        shade = 9 if seed % 4 else 8
                    elif coast < 6:
                        shade = 8 - int(coast / 2) + int(stripe > .8)
                    else:
                        shade = 2 + int(stripe > .1) + 2 * int(stripe > .95) + int(seed < 12)
                    texture.append(48 + shade)
                    depth.append(30 - j)
            data = record(0, depth=0, kind=9)[:52] + texture + depth
            (root / f"ground{number:02}.tem").write_bytes(tmp(data))
        cells += pack("<HHIBBB", x, y, variants[key] - 1, 0, 0, 0)
    theater = f"[TileSet0000]\nFileName=Ground\nTilesInSet={len(variants)+2}\n"
    (root / "TemperatMD.ini").write_bytes(to_ini(theater))
    return terrain(block(bytes(cells) + bytes(4)))


def fleet_orders(root):
    """Let the skirmish AI order a patrol boat using the normal team queue."""
    path = root / "aimd.ini"
    teams = path.read_text()
    slot = 2 if "1=WingForce\n" in teams else 1
    teams = teams.replace("[TaskForces]\n", f"[TaskForces]\n{slot}=PatrolForce\n")
    teams = teams.replace("[TeamTypes]\n", f"[TeamTypes]\n{slot}=PatrolTeam\n")
    teams = teams.replace("[AITriggerTypes]\n", """[PatrolForce]
Name=Lake patrol
0=1,Launch
Group=-1
[PatrolTeam]
Name=Patrol
House=TeamB
VeteranLevel=1
Loadable=no
Full=yes
Autocreate=yes
Prebuild=no
Reinforce=no
Recruiter=no
Suicide=no
Aggressive=yes
Priority=10
Max=1
Group=-1
Script=AdvancePlan
TaskForce=PatrolForce
[AITriggerTypes]
""")
    teams += f"StartPatrol=Patrol,PatrolTeam,<all>,1,-1,<none>,{'0' * 64},100,50,100,1,0,0,0,<none>,1,1,1\n"
    path.write_bytes(to_ini(teams))


def lake_moves():
    from battle_fields import strait

    # TMission_MOVECELL always uses x + 128*y. Leave two dry cells
    # around each stop for the team's Stray distance.
    embark, crossing, beach = (30, 37), (25, 31), (17, 28)
    sea = strait()
    if crossing not in sea or any((x + dx, y + dy) in sea for x, y in (embark, beach)
                                  for dx in range(-2, 3) for dy in range(-2, 3)):
        raise ValueError("the landing route needs two dry shores and a water crossing")

    return [f"4,{x + 128*y}" for x, y in (embark, crossing, beach)]


def landing_orders(*, waypoints=False):
    """Ferry an infantryman from the AI base to the opposite shore."""
    embark, crossing, beach = ("3,90", "3,91", "3,92") if waypoints else lake_moves()
    # 14 boards the team's transport. 8,2 unloads and releases the ferry,
    # leaving the infantry to attack buildings, then other targets.
    return f"""[General]
Sample=44
[TaskForces]
0=LandingForce
[LandingForce]
Name=Landing party
0=1,Ferry
1=1,Walker
Group=-1
[ScriptTypes]
0=CrossLake
1=AdvancePlan
[AdvancePlan]
Name=Air attack
0=0,2
1=0,1
[CrossLake]
Name=Cross the lake
0={embark}
1=14,0
2={crossing}
3={beach}
4=8,2
5=0,2
6=0,1
[TeamTypes]
0=LandingTeam
[LandingTeam]
Name=Lake assault
House=TeamB
VeteranLevel=1
Loadable=yes
Full=yes
Autocreate=yes
Prebuild=no
Reinforce=no
Recruiter=no
Suicide=no
Aggressive=no
Priority=10
Max=1
Group=-1
Script=CrossLake
TaskForce=LandingForce
[AITriggerTypes]
StartLanding=Landing,LandingTeam,<all>,1,-1,<none>,{'0' * 64},100,50,100,1,0,0,0,<none>,1,1,1
"""


def fleet_data(root, battle=False, *, landing=False):
    image, up = yard()
    (root / "SWELL.SHP").write_bytes(ripples())
    (root / "DOCK.SHP").write_bytes(image)
    (root / "DOCKUP.SHP").write_bytes(up)
    (root / "LAUNCH.SHP").write_bytes(patrol_boat())
    (root / "FERRY.SHP").write_bytes(hovercraft())
    for name in ("DOCKIC", "BOATIC", "FERRYIC"):
        (root / (name + ".SHP")).write_bytes(raw_shape(60, 48, 2, 24))
    path = root / "rulesmd.ini"
    rules = path.read_text().replace("[General]\n", "[General]\nShipyard=Dock\nWake=SWELL\n")
    rules = rules.replace("[AI]\n", "[AI]\nBuildNavalYard=Dock\n")
    rules = rules.replace("[Clear]\n", "[Clear]\nFloat=0%\nHover=100%\n")
    rules = rules.replace("[Tiberium]\n", "[Tiberium]\nFloat=0%\n")
    if "5=Pad\n" in rules:
        rules = rules.replace("5=Pad\n", "5=Pad\n6=Dock\n")
    else:
        rules = rules.replace("4=Power\n", "4=Power\n5=Dock\n")
    if battle:
        rules = rules.replace("2=Constructor\n", "2=Constructor\n3=Launch\n4=Ferry\n")
    else:
        rules = rules.replace("1=Collector\n", "1=Collector\n2=Launch\n3=Ferry\n")
    rules = register_animation(rules, "SWELL")
    rules += """[Water]
Foot=0%
Wheel=0%
Track=0%
Float=100%
Hover=100%
Buildable=no
[Dock]
Name=Dock
Image=DOCK
Strength=400
Power=-30
Armor=wood
TechLevel=1
Owner=TeamA,TeamB
Cost=240
Adjacent=5
BuildCat=Tech
Sight=8
CreateUnitSound=Ready
Factory=UnitType
Naval=yes
WaterBound=yes
WeaponsFactory=yes
DeployTime=0.005
[Launch]
Name=Launch
Size=4
Image=LAUNCH
VoiceSelect=Signal
VoiceMove=Move
VoiceAttack=Target
DieSound=Break
Strength=240
Owner=TeamA,TeamB
TechLevel=1
Prerequisite=Dock
Locomotor={2BEA74E1-7CCA-11D3-BE14-00104B62A16C}
SpeedType=Float
MovementZone=Water
Naval=yes
Weight=4
Speed=6
ROT=8
Sight=7
Cost=180
Armor=light
Category=AFV
Primary=DeckGun
[Ferry]
Name=Ferry
Size=4
Image=FERRY
VoiceSelect=Signal
VoiceMove=Move
DieSound=Break
Strength=300
Owner=TeamA,TeamB
TechLevel=1
Prerequisite=Dock
Locomotor={4A582742-9839-11D1-B709-00A024DDAFD1}
SpeedType=Hover
MovementZone=Amphibious
Naval=yes
Passengers=4
SizeLimit=3
Speed=6
ROT=8
Sight=7
Cost=180
Armor=light
Category=Transport
[DeckGun]
Report=Pulse
Damage=28
ROF=16
Range=4
Speed=60
Projectile=TestBolt
Warhead=TestImpact
OmniFire=yes
"""
    if battle:
        rules = rules.replace("[Dock]\n", "[Dock]\nAIBuildThis=yes\n")
        if landing:
            rules += "[TrialLanding]\nEnabled=yes\n"
        else:
            fleet_orders(root)
    path.write_bytes(to_ini(rules))
    path = root / "artmd.ini"
    path.write_bytes(path.read_bytes() + to_ini("""[DOCK]
Foundation=3x3
Height=2
Remapable=yes
NewTheater=no
Cameo=DOCKIC
Buildup=DOCKUP
DoorStages=8
ZShapePointMove=24,0
[LAUNCH]
Voxel=no
Facings=8
Remapable=yes
StartStandFrame=0
StandingFrames=1
StartWalkFrame=0
WalkFrames=1
Cameo=BOATIC
[FERRY]
Voxel=no
Facings=8
Remapable=yes
StartStandFrame=0
StandingFrames=1
StartWalkFrame=0
WalkFrames=1
Cameo=FERRYIC
[SWELL]
Layer=Ground
Flat=yes
Shadow=no
Rate=450
LoopCount=1
"""))


def naval_fixtures(root, engine_sidebar=False):
    production_fixtures(root, engine_sidebar=engine_sidebar)
    fleet_data(root)
    path = root / "mission.map"
    mission = path.read_bytes().replace(b"Name=Factory test", b"Name=Naval trial")
    mission = mission.replace(b"Size=0,0,24,20", b"Size=0,0,24,24")
    mission = mission.replace(b"LocalSize=2,2,20,12", b"LocalSize=2,2,20,20")
    mission = mission.replace(b"[Houses]", to_ini("""[Units]
0=Home,Launch,256,19,15,128,Guard,None,0,-1,0,-1,1,0,0
1=Away,Launch,160,27,20,0,Guard,None,0,-1,0,-1,1,0,0
2=Home,Ferry,256,17,15,128,Guard,None,0,-1,0,-1,1,0,0
[Infantry]
0=Home,Walker,256,15,15,0,Guard,0,None,0,-1,0,1,0
[Houses]"""))
    path.write_bytes(mission[:mission.index(b"[IsoMapPack5]")] + water(root) + mission[mission.index(b"[OverlayPack]"):])
