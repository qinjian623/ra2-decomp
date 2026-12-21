#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate a small playable factory mission and compare two native saves."""
import os
import subprocess
import sys
from base64 import b64encode
from math import cos, pi, sin
from pathlib import Path
from struct import pack
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
import mission_test as mt  # noqa: E402
from mission_art import shapes, tile  # noqa: E402
from tiles_test import record, tmp  # noqa: E402


class Sprite:
    """Indexed pixels in the test palette. The origin is the upper tile corner."""

    def __init__(self, width, height):
        self.w, self.h = width, height
        self.pixels = bytearray(width * height)

    def fill(self, x, y, w, h, color):
        left, right = max(x, 0), min(x + w, self.w)
        if left >= right:
            return
        for row in range(max(0, y), min(y + h, self.h)):
            start = row * self.w
            self.pixels[start + left:start + right] = bytes([color]) * (right - left)

    def disk(self, x, y, radius, color):
        for offset in range(-radius // 2, radius // 2 + 1):
            half = int(max(0, radius**2 - 4 * offset**2)**.5)
            self.fill(x - half, y + offset, 2 * half + 1, 1, color)

    def block(self, x, y, width, length, z, height, roof, left=34, right=35):
        # An isometric box. Each step in either direction projects to (±2, 1).
        x0, y0 = self.w // 2 + (x - y) * 2, self.h // 2 + x + y - z
        for i in range(-length, width):
            back = abs(i)
            front = min(2 * width - i, 2 * length + i)
            side = left if i < width - length else right
            self.fill(x0 + i * 2, y0 + front - height, 2, height, side)
            self.fill(x0 + i * 2, y0 + back - height, 2, front - back, roof)


def building(name, w, h):
    # BuildingClass::Render_Coord points at the top of the first cell. Keep the
    # base point fixed while adding the upper floors and the construction frames.
    body = Sprite(max(w, h) * 60, 2 * max(68, (w + h) * 15 + 4))
    shadow = Sprite(body.w, body.h)
    width, length = w * 15, h * 15
    shadow.block(1, 2, width - 1, length - 2, 0, 0, 1)
    box = body.block
    box(1, 1, width - 2, length - 2, 0, 5, 34, 32, 33)
    box(2, 2, width - 4, length - 4, 5, 2, 35, 23, 27)
    stages = [bytes(body.pixels)]
    if name == "Hub":
        box(5, 5, 19, 19, 7, 23, 36)
        box(4, 4, 21, 21, 23, 5, 33, 40, 41)
        box(5, 5, 19, 19, 28, 4, 37, 25, 29)
        box(10, 10, 9, 9, 32, 9, 36)
        cx, cy = body.w // 2, body.h // 2
        body.fill(cx - 1, cy - 35, 3, 23, 33)
        body.fill(cx, cy - 33, 1, 21, 36)
        body.fill(cx - 1, cy - 36, 3, 3, 43)
        body.disk(cx - 1, cy - 24, 8, 41)
        body.disk(cx - 3, cy - 25, 6, 42)
        for i in range(3):
            box(7 + 6 * i, 24, 3, 1, 13, 4, 41, 40, 40)
    elif name == "Pad":
        box(4, 4, 22, 22, 7, 1, 33)
        cx, cy = body.w // 2, body.h // 2 + 22
        for r, color in ((28, 43), (25, 34), (21, 35)):
            body.disk(cx, cy, r, color)
        for dx in (-9, 6):
            body.fill(cx + dx, cy - 6, 4, 13, 38)
        body.fill(cx - 7, cy - 1, 16, 3, 38)
        for dx in (-45, 45):
            body.disk(cx + dx, cy, 4, 42)
    elif name == "Post":
        box(5, 4, 20, 21, 7, 15, 36)
        box(4, 4, 22, 18, 22, 4, 24, 20, 25)
        for i in range(3):
            box(6, 6 + 5 * i, 18, 2, 26, 1, 29)
        box(12, 25, 5, 1, 7, 11, 36, 32, 32)
        box(10, 23, 10, 4, 18, 2, 36, 25, 29)
        for i in (6, 20):
            box(i, 25, 3, 1, 13, 5, 37, 41, 42)
    elif name == "Works":
        box(4, 4, 47, 37, 7, 26, 36)
        for i in range(5):
            box(6 + 9 * i, 4, 6, 37, 33, 4, 35, 33, 34)
            box(7 + 9 * i, 41, 4, 1, 21, 7, 42, 40, 41)
        box(50, 6, 3, 33, 7, 23, 26, 21, 29)
        box(53, 9, 1, 27, 7, 20, 33, 32, 32)
        for i in range(5):
            box(55 + 3 * i, 12, 1, 21, 7, 1, 43 if i % 2 else 33)
    elif name == "Plant":
        box(6, 7, 25, 31, 7, 17, 35, 33, 34)
        for x, y, radius, height in ((14, 14, 15, 37), (16, 29, 13, 27)):
            cx, cy = body.w // 2 + 2 * (x - y), body.h // 2 + x + y - 24
            for j in range(height):
                body.disk(cx, cy - j, radius, 25 if 5 <= j <= 10 else 34)
            body.disk(cx, cy - height, radius, 36)
            body.disk(cx, cy - height, radius - 3, 33)
            body.disk(cx, cy - height, radius - 5, 43)
        for i in range(4):
            box(29, 7 + 8 * i, 10, 5, 7, 4, 43, 34, 32)
    else:
        for i in (0, 11):
            box(5 + i, 6, 9, 18, 7, 26, 36)
            for j in range(3):
                box(4 + i, 5, 11, 20, 14 + j * 6, 3, 41, 40, 42)
            box(7 + i, 8, 5, 14, 33, 2, 43)
    complete = bytes(body.pixels)
    for row in (body.h // 2 + 13, body.h // 2 - 8):
        start = row * body.w
        stages.append(stages[0][:start] + complete[start:])
    stages.append(complete)
    shadows = [bytes(shadow.pixels)] * 4
    return shapes(body.w, body.h, [complete] * 4 + shadows), shapes(body.w, body.h, stages + shadows)


def collector():
    frames = []
    for d in range(8):
        angle = d * pi / 4
        frame = Sprite(54, 44)
        for y in range(-21, 21):
            for x in range(-26, 26):
                color = 0
                for z in range(11):
                    f = x * sin(angle) - (y + z) * 2 * cos(angle)
                    side = abs(x * cos(angle) + (y + z) * 2 * sin(angle))
                    if z < 4 and -18 < f < 18 and side < 15:
                        color = 32 if side > 10 else 34
                    if -17 < f <= 5 and side < 12 and z < 9:
                        color = 43 if side >= 9 or f < -14 or f > 2 else 34
                    if 5 < f < 17 and side < 11:
                        color = 25 if z < 5 else 40 if z < 9 else 36
                    if 17 <= f < 22 and side < 13 and z < 4:
                        color = 43 if z > 1 else 32
                frame.pixels[(y + 22) * 54 + x + 27] = color
        frames.append(frame.pixels)
    shadow = Sprite(54, 44)
    shadow.disk(29, 24, 20, 1)
    return shapes(54, 44, frames + [shadow.pixels] * 8)


def walker():
    frames = []
    for d in range(8):
        frame = Sprite(26, 46)
        frame.fill(9, 16, 3, 8, 32)
        frame.fill(14, 16, 3, 8, 33)
        frame.fill(8, 9, 10, 9, 34)
        frame.fill(8, 10, 10, 3, 28)
        frame.fill(10, 6, 6, 4, 43)
        frame.disk(13, 5, 4, 36)
        dx, dy = round(9 * sin(d * pi / 4)), round(-6 * cos(d * pi / 4))
        for i in range(10):
            frame.fill(12 + dx * i // 10, 13 + dy * i // 10, 2, 2, 32)
        frames.append(frame.pixels)
    shadow = Sprite(26, 46)
    shadow.disk(14, 24, 6, 1)
    return shapes(26, 46, frames + [shadow.pixels] * 8)


def ore(rich=False):
    frames = []
    for amount in range(12):
        pile = Sprite(60, 56)
        # Overlay_Draw_Offset raises ore by 12 pixels relative to the ground.
        for i, (x, y) in enumerate(((22, 38), (32, 37), (39, 41), (27, 45),
                                    (15, 42), (43, 38), (27, 35), (34, 44))[:amount]):
            radius = 4 + i % 3
            pile.disk(x, y + 2, radius + 1, 8)
            pile.disk(x, y, radius, 41 if rich else 44)
            pile.disk(x, y - 2, radius - 1, 42 if rich else 43)
            pile.fill(x - 2, y - 3, 3, 1, 38)
        frames.append(pile.pixels)
    return shapes(60, 56, frames + [bytes(60 * 56)] * 12)


def overlay(fill, marker):
    def repeat(n, value):
        return pack("<BHB", 0xfe, n, value)

    # Both three-cell rows fit in one 8192-byte LCW block.
    chunks = []
    index = 23 * 512 + 23
    for start in range(0, 512**2, 8192):
        if start <= index < start + 8192:
            offset = index - start
            part = (repeat(offset, fill) + repeat(3, marker) + repeat(509, fill)
                    + repeat(3, marker) + repeat(8192 - offset - 515, fill))
        else:
            part = repeat(8192, fill)
        chunks.append(pack("<HH", len(part) + 1, 8192) + part + b"\x80")
    return b64encode(b"".join(chunks))


def wrench():
    # TechnoClass::Draw_Post_Render requests animation frames 0..6 while repairing.
    frames = []
    for step in (-3, -2, -1, 0, 1, 2, 3):
        frame = Sprite(30, 30)
        angle = pi / 4 + step * 0.13
        c, s = cos(angle), sin(angle)
        for y in range(-15, 15):
            for x in range(-15, 15):
                along, side = c * x - s * y, s * x + c * y
                end = (along + 8)**2 + side**2
                jaw = (along - 7)**2 + side**2
                color = 0
                if -9 < along < 8 and abs(side) < 2.7:
                    color = 32 if abs(side) >= 1.7 else 43
                if end < 16:
                    color = 32 if end > 9 or end < 3 else 43
                if jaw < 31:
                    color = 32 if jaw > 21 else 37
                    if along > 6 and abs(side) < 2.5:
                        color = 32 if along <= 7 or abs(side) > 1.6 else 0
                frame.pixels[(y + 15) * 30 + x + 15] = color
        frames.append(frame.pixels)
    return shapes(30, 30, frames)


def production_fixtures(folder, engine_sidebar=False):
    mt.fixtures(folder, engine_sidebar=engine_sidebar)
    # Wipe_Depth uses the clear tile's depth plane during partial redraws.
    # Without it the previous ore image masks the next one at the same depth.
    depth = bytes(30 - y for y in range(29) for _ in range(60 - 4 * abs(y - 14)))
    for number, image in enumerate((tile(3), tile(91, True)), 1):
        ground = record(0, depth=0)[:52] + image[52:] + depth
        (folder / f"ground0{number}.tem").write_bytes(tmp(ground))
    colors = bytearray((folder / "Isotem.pal").read_bytes())
    colors[3:6] = bytes([3, 4, 5])  # Bootstrap's test colour.
    (folder / "TEMPERAT.PAL").write_bytes(colors)
    common = {"WRENCH.SHP": wrench(), "POWEROFF.SHP": mt.raw_shape()}
    # BuildingClass draws from (198,446) in this uncompressed depth plane.
    common["BUILDNGZ.SHA"] = mt.raw_shape(512, 640, 1, 65)
    if engine_sidebar:
        from trial_sidebar import placement
        (folder / "PALETTE.PAL").write_bytes(colors)
        common["PLACE.SHP"] = placement()
        common["DARKEN.SHP"] = mt.raw_shape(60, 48, 1, 34)
    (folder / "conqmd.mix").write_bytes(mt.archive(common))
    rules = mt.rules.replace('Sample=42', '''Sample=42
BuildSpeed=0.5
BuildupTime=0.01
HarvesterUnit=Collector
HarvesterLoadRate=1
HarvesterDumpRate=0.003
HarvesterTooFarDistance=30''')
    rules = rules.replace("0=Probe", "0=Probe\n1=Collector").replace("Cost=1000", "Cost=200")
    rules = rules.replace("Prerequisite=\n", "Prerequisite=Works\nTechLevel=1\n")
    rules += '''[AI]
BuildConst=Hub
BuildBarracks=Post
BuildWeapons=Works
BuildRefinery=Plant
[BuildingTypes]
0=Hub
1=Post
2=Works
3=Plant
4=Power
[InfantryTypes]
0=Walker
[Walker]
Name=Walker
Image=WALKER
VoiceSelect=Signal
VoiceMove=Move
VoiceAttack=Target
DieSound=Down
Strength=80
Owner=TeamA,TeamB
TechLevel=1
Prerequisite=Post
Locomotor={4A582744-9839-11D1-B709-00A024DDAFD1}
SpeedType=Foot
MovementZone=Infantry
Speed=4
Sight=6
Cost=100
Armor=none
Category=Soldier
Primary=ProbeBeam
[Collector]
Name=Collector
Image=MINE
VoiceSelect=Signal
VoiceMove=Move
VoiceHarvest=Gather
DieSound=Break
Strength=200
Owner=TeamA,TeamB
TechLevel=1
Prerequisite=Works
Locomotor={4A582741-9839-11D1-B709-00A024DDAFD1}
SpeedType=Track
MovementZone=Normal
Speed=6
ROT=8
Sight=6
Cost=120
Armor=light
Category=Support
Harvester=yes
ResourceGatherer=yes
Dock=Plant
Storage=4
'''
    vehicle = mt.art[mt.art.index("[PROBE]"):]
    art = mt.art + "Cameo=CARICON\n" + vehicle.replace("PROBE", "MINE") + "Cameo=OREICON\n"
    art += '''[WALKER]
Sequence=Steps
Cameo=MANICON
Remapable=yes
[Steps]
'''
    actions = ('Ready Guard Prone Walk FireUp Down Crawl Up FireProne Idle1 Idle2 '
               'Die1 Die2 Die3 Die4 Die5 Cheer Panic')
    for action in actions.split():
        art += f"{action}=0,1,1\n"
    (folder / "WALKER.SHP").write_bytes(walker())
    (folder / "MINE.SHP").write_bytes(collector())
    for name in ("CAR", "ORE", "MAN"):
        (folder / f"{name}ICON.SHP").write_bytes(mt.raw_shape(60, 48, 2, 24))
    for name, w, h, cost, power, flags in (
            ("Hub", 2, 2, 400, 200, "ConstructionYard=yes\nFactory=BuildingType\nUnsellable=yes"),
            ("Post", 2, 2, 160, -25, "Factory=InfantryType"),
            ("Works", 5, 3, 240, -45, "Factory=UnitType\nWeaponsFactory=yes\nDeployTime=0.005"),
            ("Plant", 3, 3, 320, -60, "DockUnload=yes\nRefinery=yes\nStorage=100\nFreeUnit=Collector"),
            ("Power", 2, 2, 160, 100, "Powered=no")):
        image = name.upper()
        rules += f'''[{name}]
Name={name}
Image={image}
Strength=400
Power={power}
Armor=wood
TechLevel=1
Owner=TeamA,TeamB
Cost={cost}
Adjacent=5
BuildCat=Tech
Sight=8
CreateUnitSound=Ready
{flags}
'''
        art += f'''[{image}]
Foundation={w}x{h}
Height=2
Remapable=yes
NewTheater=no
Cameo={image}IC
Buildup={image}UP
DoorStages=8
ZShapePointMove=24,0
'''
        data, up = building(name, w, h)
        (folder / f"{image}.SHP").write_bytes(data)
        (folder / f"{image}UP.SHP").write_bytes(up)
        (folder / f"{image}IC.SHP").write_bytes(mt.raw_shape(60, 48, 2, 24))
    # TiberiumClass::Read_INI chooses the twelve overlay variants 27..38 for
    # Image=2. Reserve the unused lower indices so their IDs match overlay.hh.
    rules = rules.replace("[Ore]", "[Ore]\nImage=2\nGrowthPercentage=0\nSpreadPercentage=0")
    rules += "[Tiberium]\nFoot=100%\nWheel=100%\nTrack=100%\nBuildable=no\n[OverlayTypes]\n"
    for i in range(39):
        rules += f"{i}=Pile{i:02}\n"
    for i in range(27, 39):
        rules += f"[Pile{i:02}]\nImage=PILE\nLand=Tiberium\nTiberium=yes\n"
    (folder / "PILE.SHP").write_bytes(ore())
    (folder / "rulesmd.ini").write_bytes(mt.to_ini(rules))
    (folder / "artmd.ini").write_bytes(mt.to_ini(art))
    map_file = folder / "mission.map"
    mission = map_file.read_bytes().replace(b"Name=Signal test", b"Name=Factory test")
    base = "[Structures]\n0=Home,Hub,256,16,18,0,None,0,0,1,0,0,None,None,None,0,0\n"
    mission = mission[:mission.index(b"[Units]")] + mt.to_ini(base) + mission[mission.index(b"[Houses]"):]
    mission += b"[OverlayPack]\r\n1=" + overlay(255, 27) + b"\r\n"
    mission += b"[OverlayDataPack]\r\n1=" + overlay(0, 8) + b"\r\n"
    map_file.write_bytes(mission)


def check(exe, root):
    production_fixtures(root)
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy",
               XDG_CONFIG_HOME=str(root / "config"), RA2_CONFIG_READONLY="1")
    env.pop("RA2_TEST_FACTORY_SAVE", None)

    def run(slot=None):
        options = dict(env, RA2_TEST_FACTORY_SAVE=slot) if slot else env
        p = subprocess.run([exe, "--production-mission"], cwd=root, env=options, capture_output=True,
                           text=True, timeout=90)
        text = p.stdout + p.stderr
        if (p.returncode or "Native production, training, vehicle exit and harvesting OK" not in p.stdout
                or "Sanitizer" in text or "runtime error:" in text):
            raise AssertionError(f"Factory test {slot or 'new'} exited {p.returncode}\n{text[-4000:]}")
        return [line for line in p.stdout.splitlines() if line.startswith("tick ")]

    continuous = run()
    assert len(continuous) == 1150 - 380
    for slot, frame in (("orders", 380), ("cargo", 555)):
        restored = run(slot)
        expected = continuous[frame - 380:]
        assert len(restored) == len(expected)
        for normal, actual in zip(expected, restored):
            if normal != actual:
                raise AssertionError(f"Factory save diverged after frame {frame}\n{normal}\n{actual}")
    print("Production queues, mouse orders, occupied sites and two ore deliveries passed. "
          "770 production frames and 595 mining frames matched after restart.")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 factory ") as directory:
        check(Path(sys.argv[1]).resolve(strict=True), Path(directory))
