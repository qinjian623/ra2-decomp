#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run up to seven original-engine skirmish AIs using only small, generated test data."""
import os
import subprocess
import sys
from base64 import b64encode
from math import cos, pi, sin
from pathlib import Path
from struct import pack
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from battle_fields import layout  # noqa: E402
from map_view_test import make_map  # noqa: E402
from mission_test import to_ini  # noqa: E402
from mission_art import shapes  # noqa: E402
from production_mission_test import Sprite, production_fixtures  # noqa: E402


def constructor():
    """Tracked construction vehicle with a folded crane, in eight directions."""
    frames = []
    for facing in range(8):
        frame = Sprite(60, 56)
        c, s = cos(facing * pi / 4), sin(facing * pi / 4)
        for y in range(-27, 18):
            for x in range(-28, 28):
                color = 0
                for z in range(18):
                    front = x * s - (y + z) * 2 * c
                    side = abs(x * c + (y + z) * 2 * s)
                    if -21 < front < 21 and side < 16 and z < 5:
                        color = 32 if z < 3 else 34
                    if -19 < front < 19 and side < 13 and z < 10:
                        color = 24 if z < 9 else 29
                    if 9 < front < 20 and side < 10 and z < 14:
                        color = 36 if z > 12 else 40 if z > 9 else 35
                    if -16 < front < -4 and side < 9 and z < 14:
                        color = 35 if z > 12 else 33
                    if -14 < front < 18 and side < 3 and 13 < z < 18:
                        color = 32 if front > 14 else 43 if z > 15 else 44
                frame.pixels[(y + 28) * 60 + x + 30] = color
        frames.append(frame.pixels)
    shadow = Sprite(60, 56)
    shadow.disk(33, 30, 23, 1)
    return shapes(60, 56, frames + [shadow.pixels] * 8)


def ore(fill, marker, players=2, lake=False):
    """One six-cell patch at each base and one between the bases."""
    def repeat(n, value):
        return pack("<BHB", 0xfe, n, value)

    patches = layout(players).deposits(players, lake)
    rows = sorted(row * 512 + x for x, y in patches for row in (y, y + 1))
    result = bytearray()
    for start in range(0, 512**2, 8192):
        data = bytearray()
        pos = start
        for i in rows:
            if start <= i < start + 8192:
                data += repeat(i - pos, fill) + repeat(3, marker)
                pos = i + 3
        data += repeat(start + 8192 - pos, fill)
        result += pack("<HH", len(data) + 1, 8192) + data + b"\x80"
    return b64encode(result)


def setup_map(path, players=2, lake=False, *, strait=False):
    # Keep the generated road and timer events, and let the multiplayer
    # loader place one construction vehicle at each chosen waypoint.
    original = path.read_bytes()
    basic = original[:original.index(b"[Structures]")].replace(b"Player=Home\r\n", b"")
    basic = basic.replace(b"MultiplayerOnly=no", b"MultiplayerOnly=yes")
    basic = basic.replace(b"Factory test", b"Base battle")
    picture = make_map(21, 17)
    basic += picture[picture.index(b"[PREVIEW]"):] + b"\r\n"
    terrain = original[original.index(b"[IsoMapPack5]"):original.index(b"[OverlayPack]")]
    board = layout(players)
    if lake:
        from trial_naval import water
        from battle_fields import strait as channel
        terrain = water(path.parent, sea=channel() if strait else board.water())
    elif players > 4:
        from map_view_test import block
        from skirmish_map import terrain as pack_terrain
        cells = b"".join(pack("<HHIBBB", x, y, 1, 0, 0, 0) for x, y in board.road())
        terrain = pack_terrain(block(cells + bytes(4)))
    starts = board.starts[:players]
    header = f"""[Map]
Size=0,0,{board.width},{board.height}
LocalSize=2,2,{board.width - 4},{board.height - 6}
Theater=TEMPERATE
[Header]
NumberStartingPoints={players}
"""
    header += "".join(f"Waypoint{i + 1}={x},{y}\n" for i, (x, y) in enumerate(starts))
    header += "[Waypoints]\n" + "".join(f"{i}={1000 * y + x}\n" for i, (x, y) in enumerate(starts))
    data = basic + to_ini(header) + terrain
    data += b"[OverlayPack]\r\n1=" + ore(255, 27, players, lake) + b"\r\n"
    data += b"[OverlayDataPack]\r\n1=" + ore(0, 8, players, lake) + b"\r\n"
    path.write_bytes(data)


def setup_rules(path, players=2):
    rules = path.read_text()
    # Multiplayer slots 0 and 1 use scheme indices 3 and 11.
    colors = """[Colors]
Grey=0,0,140
Red=0,255,255
Brown=50,100,170
LightGrey=0,0,220
Gold=40,210,230
Blue=160,255,255
DarkRed=10,255,160
AlliedLoad=100,100,240
SovietLoad=120,180,240
"""
    if players > 2:
        # Multiplayer colour slots 2 and 3 use scheme indices 21 and 29.
        colors += """Orange=18,255,255
Green=88,255,225
Purple=193,175,200
Pink=220,135,245
Cyan=130,200,255
Yellow=43,255,255
"""
    if players > 4:
        # The remaining seats use scheme indices 13, 25, 17 and 15.
        lines = colors.splitlines()
        for a, b in ((7, 10), (8, 12), (9, 14)):
            lines[a], lines[b] = lines[b], lines[a]
        colors = "\n".join(lines) + "\n"
    rules = rules[:rules.index("[Colors]")] + colors + rules[rules.index("[AI]"):]
    rules = rules.replace("[General]\n", """[General]
BaseUnit=Constructor
GDIPowerPlant=Power
NodRegularPower=Power
NodAdvancedPower=Power
ThirdPowerPlant=Power
AIAutoDeployFrameDelay=30,30,30
UseMinDefenseRule=no
AIPickWallDefensePercent=0,0,0
""")
    rules = rules.replace("1=Collector\n", "1=Collector\n2=Constructor\n")
    rules = rules.replace("BuildConst=Hub\n", "BuildConst=Hub\nBuildPower=Power\n")
    # Power is chosen by the AI's power rules, not the normal base queue.
    for name in ("Hub", "Post", "Works", "Plant"):
        rules = rules.replace(f"[{name}]\n", f"[{name}]\nAIBuildThis=yes\n")
    # ShortGame removes surviving infantry with C4 when the last building falls.
    rules += """[CombatDamage]
C4Warhead=TestImpact
CrushWarhead=TestImpact
[Constructor]
Name=Constructor
Image=RIG
VoiceSelect=Signal
VoiceMove=Move
DieSound=Break
Strength=200
Owner=TeamA,TeamB
TechLevel=-1
Locomotor={4A582741-9839-11D1-B709-00A024DDAFD1}
SpeedType=Track
MovementZone=Normal
Speed=6
ROT=8
Sight=6
Cost=400
Armor=light
Category=Support
DeploysInto=Hub
"""
    path.write_bytes(to_ini(rules))


# A pair of mixed teams. Mission 0 means attack, with buildings first
# (quarry 2) followed by any enemy (quarry 1). The trigger has no precondition.
ai = f"""[General]
Sample=44
[TaskForces]
0=AttackForce
[AttackForce]
Name=Advance
0=1,Probe
1=1,Walker
Group=-1
[ScriptTypes]
0=AdvancePlan
[AdvancePlan]
Name=Attack the base
0=0,2
1=0,1
[TeamTypes]
0=AdvanceTeam
[AdvanceTeam]
Name=Mobile attack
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
Max=2
Group=-1
Script=AdvancePlan
TaskForce=AttackForce
[AITriggerTypes]
StartAttack=Advance,AdvanceTeam,<all>,1,-1,<none>,{'0' * 64},50,10,80,1,0,0,0,<none>,1,1,1
"""


def base_fixtures(root, players=2, engine_sidebar=False, lake=False, *, strait=False):
    production_fixtures(root, engine_sidebar=engine_sidebar)
    for name in ("sidec01.mix", "sidenc01.mix", "sidec01md.mix"):
        (root / name.replace("01", "02")).write_bytes((root / name).read_bytes())
    setup_map(root / "mission.map", players, lake, strait=strait)
    setup_rules(root / "rulesmd.ini", players)
    teams = ai
    if strait:
        from trial_naval import landing_orders
        teams = landing_orders()
    (root / "aimd.ini").write_bytes(to_ini(teams))
    art = root / "artmd.ini"
    rig = art.read_text().split("[MINE]", 1)[1].split("[", 1)[0]
    art.write_bytes(art.read_bytes() + to_ini("[RIG]" + rig))
    (root / "RIG.SHP").write_bytes(constructor())


def configure_opponents(root, credits, difficulty, *, redeploy=False, destroy_all=False, starting_units=0,
                        build_off_ally=False, ai_levels=0):
    # Leave the default fixture byte-for-byte identical so previous F6
    # saves retain the same filename. Network peers compare this file.
    if (credits == 10000 and difficulty == "normal" and
            not (redeploy or destroy_all or starting_units or build_off_ally or ai_levels)):
        return
    path = root / "rulesmd.ini"
    rules = path.read_text()
    # Skirmish assigns the handicap to the AI, so DIFF_EASY (0) is the
    # toughest opponent, as in AI_Difficulty_Name in skirmish.cpp.
    level = {"easy": 2, "normal": 1, "hard": 0}[difficulty]
    settings = f"Money={credits}\nAIDifficulty={level}\n" if (credits, level) != (10000, 1) else ""
    if ai_levels:
        settings += f"AILevels={ai_levels}\n"
    if starting_units:
        from configparser import ConfigParser
        settings += f"UnitCount={starting_units}\n"
        # GenerateStartingUnits budgets from the permitted types' mean cost.
        # Keep optional engineers, boats and other support units out of it.
        catalog = ConfigParser(interpolation=None)
        catalog.read_string(rules)
        for section in ("VehicleTypes", "InfantryTypes", "AircraftTypes"):
            if section not in catalog:
                continue
            for unit in catalog[section].values():
                allowed = "yes" if unit in ("Probe", "Walker") else "no"
                header = f"[{unit}]\n"
                rules = rules.replace(header, header + f"AllowedToStartInMultiplayer={allowed}\n", 1)
    if redeploy:
        settings += "MCVRedeploys=yes\n"
        rules = rules.replace("[Hub]\n", "[Hub]\nUndeploysInto=Constructor\n")
    if build_off_ally:
        settings += "BuildOffAlly=yes\n"
        # The extra i in "Eligibile" is part of the original engine's INI key.
        rules = rules.replace("[Hub]\n", "[Hub]\nEligibileForAllyBuilding=yes\n", 1)
    if destroy_all:
        settings += "ShortGame=no\n"
    rules = rules.replace("Shroud=no\n", "Shroud=no\n" + settings, 1)
    if level != 1 or ai_levels:
        rules = rules.replace("[Easy]\nFirePower=1.0", "[Easy]\nFirePower=1.10\nBuildTime=0.90")
        rules = rules.replace("[Difficult]\nFirePower=1.0", "[Difficult]\nFirePower=0.85\nBuildTime=1.20")
    path.write_bytes(to_ini(rules))


def check(exe, root):
    base_fixtures(root)
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy",
               XDG_CONFIG_HOME=str(root / "config"), RA2_CONFIG_READONLY="1")
    env.pop("RA2_TEST_BASE_RESUME", None)

    def run(resume=False):
        options = dict(env, RA2_TEST_BASE_RESUME="1") if resume else env
        proc = subprocess.run([exe, "--base-mission"], cwd=root, env=options, timeout=90,
                              text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        text = proc.stdout
        if (proc.returncode or "Native base expansion, mining, attack and restart OK" not in text
                or "Sanitizer" in text or "runtime error:" in text):
            raise AssertionError(f"Base battle returned {proc.returncode}\n{text[-3000:]}")
        return [line for line in text.splitlines() if line.startswith("tick ")]

    whole = run()
    restored = run(True)
    assert whole and whole[0].startswith("tick 541 ") and len(whole) == len(restored)
    for normal, actual in zip(whole, restored):
        if normal != actual:
            raise AssertionError(f"Base battle diverged after save\n{normal}\n{actual}")
    print(f"Native AI built a base, mined ore and won. {len(whole)} matching frames after reload.")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 base battle ") as directory:
        check(Path(sys.argv[1]).resolve(strict=True), Path(directory))
