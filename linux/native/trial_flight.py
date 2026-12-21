# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate the flight range, one original voxel craft and its landing pad."""
from struct import pack

from mission_test import raw_shape, to_ini
from mission_art import palette, shapes
from production_mission_test import building, production_fixtures


def kite(icon=None):
    # Each vertical span contains palette indices from bottom to top. A swept
    # delta with paired lift engines, a glass canopy and house-coloured tips.
    def column(x, y):
        if 9 <= y <= 13 and -11 <= x <= 6:
            if x == -11:
                return 2, (33, 43, 44, 43, 33)
            return 1, (32, 34, 35, 24, 28, 35, 37) if y <= 12 else (32, 34, 24, 28, 37)
        if y <= 3 and -16 <= x <= 16 - 2 * y:
            glass = 2 <= x <= 10 - y and y <= 2
            return 0, (32, 33, 34, 36, 37, 36) + ((40, 41, 42) if glass else (27, 29))
        if 3 <= y <= 7 and -16 <= x <= -13:
            return 4, (33, 36, 25, 29) if y != 7 else (33, 37)
        if -10 <= x <= 15 - y * 5 // 4:
            return 3, (33, 24, 29) if y >= 15 or x < -7 else (33, 35, 37)
        return 0, ()

    width, length, height = 33, 37, 9
    first, last, spans = [], [], bytearray()
    for y in range(length):
        for x in range(width):
            low, colors = column(x - width // 2, abs(y - length // 2))
            if not colors:
                first.append(-1)
                last.append(-1)
                continue
            if icon is not None:
                icon[(y + 1) * 60 + x + 13] = colors[-1]
            first.append(len(spans))
            spans.extend((low, len(colors)))
            for color in colors:
                spans.extend((color, 1))
            spans.append(len(colors))
            gap = height - low - len(colors)
            if gap:
                spans.extend((gap, 0, 0))
            last.append(len(spans) - 1)
    offset = 4 * width * length
    body = pack(f"<{len(first) * 2}i", *first, *last) + spans
    matrix = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)
    header = pack("<16s4i2B", b"Voxel Animation", 1, 1, 1, len(body), 16, 31)
    layer = pack("<16siiB3x", b"wing", 0, 1, 2)
    bounds = (-width / 2, -length / 2, 0, width / 2, length / 2, height)
    tail = pack("<3i19f4B", 0, offset, 2 * offset, 0.5, *matrix, *bounds, width, length, height, 4)
    animation = pack("<16s2i16s12f", b"Kite", 1, 1, b"wing", *matrix)
    return header + palette() + layer + body + tail, animation


def aircraft_data(root):
    icon = bytearray([34] * (60 * 38) + [33] * (60 * 10))
    model, transform = kite(icon)
    (root / "KITE.VXL").write_bytes(model)
    (root / "KITE.HVA").write_bytes(transform)
    data, up = building("Pad", 2, 2)
    (root / "PAD.SHP").write_bytes(data)
    (root / "PADUP.SHP").write_bytes(up)
    (root / "PADIC.SHP").write_bytes(raw_shape(60, 48, 2, 24))
    (root / "KITEIC.SHP").write_bytes(shapes(60, 48, [icon, bytes(60 * 48)]))
    path = root / "rulesmd.ini"
    rules = path.read_bytes().replace(b"4=Power\r\n", b"4=Power\r\n5=Pad\r\n")
    rules += to_ini("""[Pad]
Name=Pad
Image=PAD
Strength=400
Power=-30
Armor=wood
TechLevel=1
Owner=TeamA,TeamB
Cost=180
Adjacent=5
BuildCat=Tech
Sight=8
CreateUnitSound=Ready
Factory=AircraftType
Helipad=yes
UnitReload=yes
[AircraftTypes]
0=Kite
[Kite]
Name=Kite
Image=KITE
VoiceSelect=Signal
VoiceMove=Move
VoiceAttack=Target
DieSound=Break
Strength=220
Owner=TeamA,TeamB
TechLevel=1
Prerequisite=Pad
Locomotor={4A582746-9839-11D1-B709-00A024DDAFD1}
SpeedType=Winged
MovementZone=Fly
Speed=12
ROT=6
Sight=8
Cost=250
Armor=light
Category=AirPower
Primary=KiteBeam
Landable=yes
AirportBound=no
FlightLevel=400
Dock=Pad
Ammo=8
[KiteBeam]
Report=Pulse
Damage=80
ROF=16
Range=5
Speed=60
Projectile=TestBolt
Warhead=TestImpact
OmniFire=yes
""")
    path.write_bytes(rules)
    path = root / "artmd.ini"
    path.write_bytes(path.read_bytes() + to_ini("""[PAD]
Foundation=2x2
Height=1
Remapable=yes
NewTheater=no
Cameo=PADIC
Buildup=PADUP
ZShapePointMove=24,0
NormalZAdjust=28
DockingOffset0=32,32,0
[KITE]
Voxel=yes
Remapable=yes
Cameo=KITEIC
"""))


def air_support(root):
    """Give both skirmish countries a landing pad, aircraft and an AA weapon."""
    aircraft_data(root)
    path = root / "rulesmd.ini"
    rules = path.read_text().replace("[Pad]\n", "[Pad]\nAIBuildThis=yes\n")
    rules = rules.replace("[AI]\n", "[AI]\nBuildHelipad=Pad\n")
    rules = rules.replace("[General]\n", "[General]\nPadAircraft=Kite\nSeparateAircraft=yes\n")
    rules = rules.replace("AirportBound=no", "AirportBound=yes\nMoveToShroud=yes")
    rules = rules.replace("AA=no", "AA=yes")
    path.write_bytes(to_ini(rules))
    path = root / "aimd.ini"
    teams = path.read_text()
    teams = teams.replace("[TaskForces]\n", "[TaskForces]\n1=WingForce\n")
    teams = teams.replace("[TeamTypes]\n", "[TeamTypes]\n1=WingTeam\n")
    teams = teams.replace("[AITriggerTypes]\n", """[WingForce]
Name=Air patrol
0=1,Kite
Group=-1
[WingTeam]
Name=Air attack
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
TaskForce=WingForce
[AITriggerTypes]
""")
    teams += f"StartFlight=Flight,WingTeam,<all>,1,-1,<none>,{'0' * 64},100,50,100,1,0,0,0,<none>,1,1,1\n"
    path.write_bytes(to_ini(teams))


def flight_fixtures(root, engine_sidebar=False):
    production_fixtures(root, engine_sidebar=engine_sidebar)
    aircraft_data(root)
    path = root / "mission.map"
    mission = path.read_bytes().replace(b"Name=Factory test", b"Name=Flight range")
    path.write_bytes(mission.replace(b"[Houses]", to_ini("""1=Away,Hub,256,23,21,0,None,0,0,1,0,0,None,None,None,0,0
2=Away,Post,256,19,25,0,None,0,0,1,0,0,None,None,None,0,0
[Aircraft]
0=Home,Kite,256,19,20,128,Guard,None,0,-1,0,0
[Houses]""")))
