#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Test map placements with generated rectangles and boxes in nested MIX files."""
import os
from pathlib import Path
from struct import pack
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[2]/"native"))
sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"voxel"))
from landscape_test import terrain, archive, make_data  # noqa: E402
from model_test import vxl, hva, RGB  # noqa: E402


def shape(*colors, rle=False):
    header = pack("<4H", 0, 5, 3, len(colors))
    body = b""
    for color in colors:
        start = 8 + 24*len(colors) + len(body)
        if rle:
            header += pack("<4HB11xI", 0, 0, 5, 3, 3, start)
            # Odd row lengths exercise the original RLE blitter.
            body += (pack("<H",9) + bytes([0, 1, color, color, color, 0, 1]))*3
        elif color:
            header += pack("<4HB11xI", 1, 1, 3, 1, 1, start)
            body += bytes([color])*3
        else:
            header += bytes(24)
    return header + body


def fixtures(root):
    meta, _, grid, overlay, details = terrain()
    objects = b"""[Terrain]
18014=PLANT
18018=BAD
junk=PLANT
900900=PLANT
[Structures]
0=Neutral,CABIN,100,16,18,0,None
1=Neutral,CABIN,256,17,18,0,None
2=Neutral,HIDDEN,256,18,18,0,None
3=Neutral,CABIN,100,-1,18
[Smudge]
0=MARK,15,18,0
1=MARK,15,19,1
"""
    (root/"objects.yrm").write_bytes(meta+grid+overlay+details+objects)
    army = b"""[Units]
0=Orange,BLOCK,192,14,17,64,Guard,None,0,-1,0
1=Blue,CART,256,15,17,0,Guard,None,0,-1,0
2=Blue,BLOCK,256,14,16,64,Guard,None,0,-1,0
[Infantry]
0=Blue,MARKER,256,16,17,2,Guard Area,64,None,0,-1,1
1=Blue,MARKER,256,17,17,5,Guard Area,64,None,0,-1,1
[Aircraft]
0=Orange,WING,256,17,17,128,Guard
[orange]
Color=Warm
"""
    (root/"army.yrm").write_bytes(meta+grid+army)
    rules = b"""[OverlayTypes]
0=EMPTY
1=EMPTYB
2=EMPTYC
3=SPAN
[TerrainTypes]
0=PLANT
1=BAD
[BuildingTypes]
0=CABIN
1=HIDDEN
[SmudgeTypes]
0=MARK
[VehicleTypes]
0=BLOCK
1=CART
[InfantryTypes]
0=MARKER
[AircraftTypes]
0=WING
[Colors]
Warm=0,255,255
Cold=85,255,255
[Orange]
Color=Cold
[Blue]
Color=Cold
[BLOCK]
Image=CUBE
Turret=yes
NoShadow=yes
IdleRate=2
WalkRate=1
[CART]
IdleRate=2
[WING]
Image=AIR
IdleRate=1
[PLANT]
Image=LEAF
IsAnimated=yes
AnimationRate=2
AnimationProbability=1
[CABIN]
Image=GATEST
[HIDDEN]
Image=GATEST
InvisibleInGame=yes
"""
    art = b"""[LEAF]
Theater=yes
[GATEST]
NewTheater=yes
Foundation=3x2
ActiveAnim=CAP
ActiveAnimDamaged=CAPD
ActiveAnimX=5
ActiveAnimY=-7
[CAP]
AltPalette=yes
Start=1
Rate=450
End=4
LoopStart=2
LoopEnd=4
LoopCount=-1
[CAPD]
AltPalette=yes
Reverse=yes
Rate=900
PingPong=yes
[CUBE]
Voxel=yes
TurretOffset=48
[AIR]
Voxel=yes
UseBuffer=yes
[CART]
Facings=8
WalkFrames=2
[MARKER]
Sequence=ReadySeq
[ReadySeq]
Ready=0,1,1
Walk=8,2,2
"""
    # Keep the stock overlay indices. Slots 24/25 are bridge decks and
    # slots 102-121 are one ore family, including its eight slope variants.
    extra = b"".join(f"{i}=TEST{i}\n".encode() for i in range(4,122))
    rules = rules.replace(b"[TerrainTypes]",extra+b"[TerrainTypes]")
    rules += b"[Tiberiums]\n0=MINERAL\n[MINERAL]\nImage=1\n"
    rules += b"".join(f"[TEST{i}]\nTiberium=yes\n".encode() for i in range(102,122))
    with TemporaryDirectory() as temp:
        folder = Path(temp)
        make_data(folder)
        theater = {p.name: p.read_bytes() for p in folder.iterdir() if p.suffix.lower() in (".tem", ".ini", ".pal")}
    unit = bytearray(theater["Isotem.pal"])
    unit[3:6] = bytes([0,63,63])
    theater["UNITTEM.PAL"] = unit
    theater["TEMPERAT.PAL"] = unit
    slope = bytearray(theater["ground02.tem"])
    slope[20+42] = 1
    theater["ground02.tem"] = slope
    theater["LEAF.TEM"] = shape(2,3,1,1,rle=True)
    sprites = {"SPAN.SHP": shape(0,0,0,0,0,0,0,1), "GTTEST.SHP": shape(1,2,0,0),
               "CAP.SHP": shape(0,3,2,1), "CAPD.SHP": shape(2,1),
               "CART.SHP": shape(0,0,16,2,*([0]*12)),
               "MARKER.SHP": shape(*([3]*8),*([0]*10),1,2,0,0,2,1),
               "CUBE.VXL": vxl(16), "CUBE.HVA": hva(1),
               "CUBETUR.VXL": vxl(2), "CUBETUR.HVA": hva(1),
               "AIR.VXL": vxl(3), "AIR.HVA": hva(1),
               "VOXELS.VPL": pack("<4i",16,31,32,0) + RGB + bytes(range(256))*32,
               "TEST24.SHP": shape(0,3), "TEST25.SHP": shape(*([0]*12),2),
               "TEST106.SHP": shape(1), "TEST115.SHP": shape(3),
               "MARK.SHP": shape(3), "BAD.SHP": shape(1,rle=True)[:-2]}
    package = {"ISOGEN.MIX": archive(theater), "CONQUER.MIX": archive(sprites),
               "LOCAL.MIX": archive({"RULESMD.INI": rules, "ARTMD.INI": art})}
    (root/"RA2.MIX").write_bytes(archive(package))


if __name__ == "__main__":
    with TemporaryDirectory() as folder:
        root = Path(folder)
        fixtures(root)
        env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_VIDEO_DRIVER="dummy",
                   SDL_RENDER_DRIVER="software", RA2_CONFIG_READONLY="1")
        subprocess.run([Path(sys.argv[1]).resolve()], cwd=root, env=env, check=True, timeout=20)
        if len(sys.argv) > 2:
            cli = Path(sys.argv[2]).resolve()
            for name, count in (("objects.yrm",5), ("army.yrm",5)):
                result = subprocess.run([cli, "--game-dir", root, "--self-test", "--terrain", name],
                                        cwd=root, env=env, timeout=10, text=True, capture_output=True)
                if (result.returncode or f"{count} map objects rendered" not in result.stdout or
                        "map animation at 15 ticks/s, pause and resume OK" not in result.stdout or
                        "Sanitizer" in result.stderr):
                    raise AssertionError(result.stdout + result.stderr)

                expected = ("5 scenery, 0 vehicle, 0 infantry" if name == "objects.yrm"
                            else "0 scenery, 1 vehicle, 1 infantry")
                result = subprocess.run([cli, "--game-dir", root, "--self-test", "--encounter", name],
                                        cwd=root, env=env, timeout=10, text=True, capture_output=True)
                if (result.returncode or expected not in result.stdout or "90 ticks" not in result.stdout or
                        "Sanitizer" in result.stderr or "runtime error:" in result.stderr):
                    raise AssertionError(result.stdout + result.stderr)
