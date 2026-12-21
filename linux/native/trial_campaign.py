# SPDX-License-Identifier: GPL-3.0-or-later
"""Two small missions using the original campaign, map selection and event formats."""
from base64 import b64encode
from struct import pack
from mission_art import tile, tmp
from map_view_test import block
from mission_test import briefings


def text(value):
    return value.replace("\n", "\r\n").encode("ascii")


def campaign(root):
    # Use the TestMission entry in BATTLEMD.INI. MAPSELMD supplies the
    # progression graph used by Map_Select_Advance and Environment.
    (root / "mapselmd.ini").write_bytes(text("""[SideA]
1=Relay
2=Intercept
[Relay]
Scenario=MISSION.MAP
0=Intercept
[Intercept]
Scenario=INTERCEPT.MAP
"""))
    briefings(root,
              ("MISSION", "Relay\nMove your scout onto the gold tiles within 30 game seconds.",
               "中继站\n在 30 个游戏秒内将侦察车开到金色地块上。"),
              ("INTERCEPT", "Intercept\nDestroy the blue scout. Keep your own scout alive.",
               "拦截\n击毁蓝色侦察车，保护己方车辆。"))
    first = root / "mission.map"
    original = first.read_bytes()
    houses = original[original.index(b"[Houses]"):original.index(b"[Map]")]
    terrain = original[original.index(b"[Map]"):]
    # One gold landing zone. Every tile has the same entry-trigger tag.
    # Declare all three tiles in the current map format. LastTilesInSet=2
    # in the legacy fixture would shift index 2 to the next (water) set.
    (root / "TemperatMD.ini").write_bytes(text("[TileSet0000]\nFileName=Ground\nTilesInSet=3\n"))
    marker = bytearray(tile(27, True))
    for n in range(52, len(marker)):
        marker[n] = 43 if marker[n] >= 11 else 44
    (root / "ground03.tem").write_bytes(tmp(marker))
    first_area = terrain.split(b"[IsoMapPack5]")[0]
    cells = bytearray()
    labels = []
    for x in range(20, 23):
        for y in range(16, 19):
            cells += pack("<HHIBBB", x, y, 2, 0, 0, 0)
            labels.append(f"{y*1000+x}=00000003")
    for x in range(14, 21):
        cells += pack("<HHIBBB", x, 20, 1, 0, 0, 0)
    first_area += b"[IsoMapPack5]\r\n1=" + b64encode(block(cells + bytes(4))) + b"\r\n"

    # The first trigger checks who entered the cells. It sets global 12
    # before the victory action. The second fires after 30 game seconds.
    first.write_bytes(text("""[Basic]
Name=Relay
NewINIFormat=4
Player=Home
MultiplayerOnly=no
NextScenario=INTERCEPT.MAP
SkipMapSelect=yes
EndOfGame=no
[Triggers]
00000001=TeamA,<none>,Arrive,0,1,1,1,0
00000002=TeamA,<none>,Timeout,0,1,1,1,0
[Tags]
00000003=0,Arrive,00000001
00000004=0,Timeout,00000002
[Events]
00000001=1,1,0,0
00000002=1,47,0,30
[Actions]
00000001=2,28,0,12,0,0,0,0,A,1,0,0,0,0,0,0,A
00000002=1,2,0,0,0,0,0,0,A
[Units]
0=Home,Probe,256,15,20,64,Guard,None,0,-1,0,-1,1,0,0
[CellTags]
""" + "\n".join(labels) + "\n") + houses + first_area)

    # The second map uses unit-loss events, independently of the Linux UI.
    # Carry over half of the funds, up to 2000. The setup has 15000.
    (root / "intercept.map").write_bytes(text("""[Basic]
Name=Intercept
NewINIFormat=4
Player=Home
MultiplayerOnly=no
EndOfGame=yes
CarryOverMoney=0.5
CarryOverCap=2000
[Triggers]
00000001=TeamA,<none>,Target,0,1,1,1,0
00000002=TeamA,<none>,Defeat,0,1,1,1,0
[Tags]
00000003=0,Target,00000001
00000004=0,Defeat,00000002
[Events]
00000001=1,9,0,1
00000002=1,9,0,0
[Actions]
00000001=1,1,0,0,0,0,0,0,A
00000002=1,2,0,0,0,0,0,0,A
[Units]
0=Home,Probe,256,19,20,128,Guard,None,0,-1,0,-1,1,0,0
1=Away,Probe,176,22,21,0,Guard,None,0,-1,0,-1,1,0,0
""") + houses + terrain)
