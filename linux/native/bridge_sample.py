#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Alder Crossing, an original two-player field with a repairable river bridge."""
import argparse
from pathlib import Path
from random import Random
from struct import pack
import sys

sys.dont_write_bytecode = True

from mission_test import archive, to_ini  # noqa: E402
from battle_fields import RIVER_STARTS as STARTS, river_layout
from file_output import write_group
from map_view_test import block
from skirmish_map import terrain
from skirmish_preview import dialog_sections
from tiles_test import record, tmp
from trial_overlays import overlay_data

MATERIALS = (0, 9, 11, 7)  # grass, water, road, rock


# A few small textures for each pattern. TMP subtiles vary the artwork
# without changing the four terrain numbers or the material of any cell.
VARIANTS = (4, 8, 3, 5)
COLORS = (((12, 26, 16), (37, 49, 23)), ((4, 20, 34), (33, 55, 52)),
          ((27, 22, 16), (55, 50, 39)), ((15, 16, 17), (41, 40, 35)))


def _texture(surface, mask, variant):
    rng = Random(9701 + 256*surface + 11*mask + variant)
    marks = {}
    for _ in range((17, 4, 12, 25)[surface]):
        x, y = rng.randrange(-26, 26), rng.randrange(-12, 13)
        if surface == 1:  # short, broken reflections
            for dx in range(rng.randrange(3, 9)):
                marks[x+dx, y] = rng.choice((1, 2, 4))
            marks[x-2, y+1] = 2
        elif surface == 0:  # a tuft catching the light
            marks[x, y+1], marks[x, y], marks[x+1, y-1] = -3, 2, 2
        else:
            for dx in range(rng.randrange(1, 3 if surface == 2 else 8)):
                marks[x+dx, y], marks[x+dx, y+1] = 2, -2

    corners = [4 if mask & (1 << side) else 0 for side in range(4)]
    pixels = bytearray()
    for y in range(-14, 15):
        radius = 30 - 2*abs(y)
        for x in range(-radius, radius):
            # Distances along the two map axes, from 0 to 59 inside the diamond.
            a, b = 30 + 2*y + x, 29 + 2*y - x
            noise = rng.random() - 0.5
            if surface == 0:
                # Adjacent diamonds share their two edge colours.
                top = (60-a)*corners[0] + a*corners[1]
                bottom = (60-a)*corners[2] + a*corners[3]
                shade = 3 + ((60-b)*top + b*bottom)/3600 + noise*2.5
            elif surface == 1:
                bank = a if mask == 1 else 59-a if mask == 2 else 60
                shade = 2.4 + max(0, 6.5 - bank/5) + noise*1.3
            elif surface == 2:
                edge = min((d for i, d in enumerate((a, 59-a, b, 59-b))
                            if mask & (1 << i)), default=60)
                shade = 5.5 + noise*2
                if edge < 7 + noise*5:
                    shade = rng.choice((3, 6, 7, 8, 8, 9, 10))
            else:
                shade = 5 + noise*3
            level = round(shade) + marks.get((x, y), 0)
            pixels.append(1 + 12*surface + max(0, min(11, level)))
    return record(1, kind=MATERIALS[surface])[:52] + pixels


def _theater(patterns):
    files = {"TEMPERATMD.INI": to_ini("[TileSet0000]\nFileName=River\nTilesInSet=4\n")}
    palette = bytearray(768)
    for i, (dark, light) in enumerate(COLORS):
        for shade in range(12):
            start = (1 + 12*i + shade)*3
            palette[start:start+3] = bytes((a*(11-shade) + b*shade + 5)//11 for a, b in zip(dark, light))
        files[f"RIVER{i+1:02}.TEM"] = tmp(*(_texture(i, mask, v) for mask, v in patterns[i]))
    files["ISOTEM.PAL"] = palette
    return archive(files)


def _cells(surfaces, spans, patterns):
    rng = Random(5989)
    corners = {(x, y) for x in range(1, 116) for y in range(1, 116) if rng.random() < .5}
    cells = bytearray()
    for (x, y), surface in surfaces.items():
        mask = 0
        if surface == 0:
            vertices = ((x, y), (x+1, y), (x, y+1), (x+1, y+1))
            mask = sum(1 << i for i, p in enumerate(vertices) if p in corners)
        elif surface == 1:
            mask = 1 if x == 55 else 2 if x == 60 else 0
        elif surface == 2:
            sides = ((x-1, y), (x+1, y), (x, y-1), (x, y+1))
            mask = sum(1 << i for i, p in enumerate(sides) if surfaces.get(p) != 2 and p not in spans)
        choices = patterns[surface]
        sub = choices.setdefault((mask, rng.randrange(VARIANTS[surface])), len(choices))
        cells += pack("<HHIBBB", x, y, surface, sub, 0, 0)
    return cells


def _field(patterns):
    surfaces, tiles, ore, spans = river_layout()
    cells = _cells(surfaces, spans, patterns) + bytes(4)
    packed = b"".join(block(cells[i:i+8192]) for i in range(0, len(cells), 8192))
    preview, markers = dialog_sections((60, 54, 0, 2, 2, 56, 50), tiles, STARTS, ore, spans,
                                       [(kind, 0) for kind in MATERIALS])
    basic = to_ini("[Basic]\nName=Alder Crossing\nNewINIFormat=4\nMultiplayerOnly=yes\n"
                   "MinPlayer=2\nMaxPlayer=2\nGameMode=standard\n")
    geometry = to_ini("[Map]\nSize=0,0,60,54\nLocalSize=2,2,56,50\nTheater=TEMPERATE\n")
    units = "[Waypoints]\n" + "".join(f"{i}={1000*y+x}\n" for i, (x, y) in enumerate(STARTS))
    units += "[Terrain]\n"
    for i, (x, y) in enumerate(((34, 52), (36, 50), (43, 43), (50, 44), (51, 45),
                                  (42, 71), (43, 68), (52, 70), (53, 69)), 1):
        units += f"{1000*y+x}=TREE{i:02}\n{1000*(114-y)+115-x}=TREE{i:02}\n"
    units += "[Structures]\n"
    for i, (name, x, y) in enumerate((("CABHUT", 52, 55), ("CABHUT", 63, 59),
                                      ("CAHSE01", 51, 65), ("CAHSE01", 63, 48),
                                      ("CAOILD", 41, 45), ("CAOILD", 73, 68))):
        units += f"{i}=Neutral,{name},256,{x},{y},0,None,0,0,1,0,0,None,None,None,0,0\n"
    return basic + preview + geometry + markers + to_ini(units) + terrain(packed) + overlay_data(spans, ore)


def write(folder):
    folder = Path(folder)
    folder.mkdir(parents=True, exist_ok=True)
    patterns = [{} for _ in MATERIALS]
    field = _field(patterns)
    files = {"RIVER.MAP": field, "TEMPERAT.MIX": _theater(patterns)}
    # Check both targets before writing either one.
    for name in files:
        target = folder / name
        if target.exists() or target.is_symlink():
            raise FileExistsError(f"Refusing to replace {target}")
    write_group((folder / name, data) for name, data in files.items())


def artwork(scratch):
    folder = Path(__file__).resolve().parents[2] / "examples" / "combined"
    if not folder.is_dir():
        from sample_art import write as write_art
        folder = scratch / "river-art"
        write_art(folder)
    return folder


def locate(scratch):
    """Use the portable map if present, or build the same pair from source."""
    folder = Path(__file__).resolve().parents[2] / "examples" / "river"
    if not folder.is_dir():
        folder = scratch / "river"
        write(folder)
    for name in ("RIVER.MAP", "TEMPERAT.MIX"):
        if not (folder / name).is_file():
            raise ValueError(f"missing river example file: {folder / name}")
    return str(folder / "RIVER.MAP")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path, help="output directory for RIVER.MAP and TEMPERAT.MIX")
    args = parser.parse_args()
    try:
        write(args.folder)
    except OSError as error:
        parser.error(str(error))
    print(args.folder / "RIVER.MAP")
