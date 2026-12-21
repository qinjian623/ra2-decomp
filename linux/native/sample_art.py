#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Write a local, original set of graphics for all nineteen trial roles."""
from pathlib import Path
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "map" / "tiles"))
import fleet_models  # noqa: E402
import industry_art  # noqa: E402
import mission_art  # noqa: E402
import outpost_art  # noqa: E402
import rover_model  # noqa: E402
import unit_art  # noqa: E402
from service_art import service  # noqa: E402

BUILDINGS = {"Hub": "OUTPOST", "Post": "BARRACK", "Works": "FORGE", "Plant": "FOUNDRY",
             "Power": "ARC", "Watch": "LOOKOUT", "Pad": "HELIPAD", "Dock": "WHARF",
             "Revenue": "EXCHANGE", "Clinic": "AID", "Garage": "REPAIR"}
INFANTRY = {"Walker": "BEACON", "Fixer": "MENDER"}
VEHICLES = {"Probe": "ROVER", "Collector": "HAULER", "Constructor": "RIGGER",
            "Launch": "SKIFF", "Ferry": "BARGE"}
AIRCRAFT = {"Kite": "TWIN"}
SIZES = {"Works": "5x3", "Plant": "3x3", "Dock": "3x3"}


def icon(points):
    """Fit a silhouette above the twelve rows reserved for the button label."""
    left = min(x for x, y in points)
    top = min(y for x, y in points)
    width = max(x for x, y in points) - left + 1
    height = max(y for x, y in points) - top + 1
    scale = min(54/width, 31/height)
    pixels = bytearray(60*48)
    for y in range(48):
        for x in range(60):
            ink = 3 if y > 24 + x//6 % 4 else 36 + sum(y >= n for n in (8, 15, 19))
            if (x-46)**2 + (y-11)**2 < 49:
                ink = 7
            pixels[y*60+x] = ink if y < 36 else 3
    for y in range(1, 35):
        for x in range(2, 58):
            u = left + int(width/2 + (x-29.5)/scale)
            v = top + int(height/2 + (y-17.5)/scale)
            ink = points.get((u, v))
            if ink:
                pixels[y*60+x] = ink
    return outpost_art.shp([pixels], 60, 48)


def sprite_icon(body, width):
    return icon({(i % width, i // width): ink for i, ink in enumerate(body) if ink})


def model_icon(parts):
    # All pieces of a vehicle share one origin. Project each voxel in
    # depth order so the icon shows the same attachments as the model.
    voxels = []
    for _, width, length, _, _, column in parts:
        for y in range(length):
            for x in range(width):
                a, b = x - width//2, y - length//2
                bottom, colors = column(a, b)
                for z, color in enumerate(colors, bottom):
                    voxels.append((a+b+z, 2*(a-b), a+b-3*z, color))
    points = {}
    for _, x, y, color in sorted(voxels):
        for dx, dy in ((-2,0),(-1,-1),(-1,0),(0,-1),(0,0),(0,1),(1,0),(1,1)):
            points[x+dx, y+dy] = color
    return icon(points)


def sheets(role):
    if role in SIZES:
        return (industry_art.W, industry_art.H,
                [industry_art.industry(role, stage) for stage in range(2)],
                [industry_art.build_industry(role, stage) for stage in range(6)])
    base = {"Hub": outpost_art.signal_house, "Post": outpost_art.workshop}.get(role)
    main = [base(stage) if base else service(role, stage) for stage in range(2)]
    return outpost_art.W, outpost_art.H, main, None


def pack_art():
    files = unit_art.unit_files()
    # The four-wheel scout also uses indices 40..47 for headlights and glass.
    colors = outpost_art.palette()[:120] + mission_art.palette()[120:]
    files["CAMEO.PAL"] = files["UNITTEM.PAL"] = colors
    files.update(rover_model.rover())
    files.update(fleet_models.fleet())

    def sprite(frames, width, height):
        for f in frames:
            if len(f.body) != width*height or len(f.shadow) != width*height:
                raise ValueError("mismatched sprite and mask dimensions")
        return outpost_art.shp([f.body for f in frames] + [f.shadow for f in frames], width, height)

    art = files.pop("ART.INI").decode("ascii").replace("\r", "")
    files["BUILDUP.SHP"] = sprite([outpost_art.construction(i) for i in range(6)], outpost_art.W, outpost_art.H)
    for role, stem in BUILDINGS.items():
        width, height, main, build = sheets(role)
        files[stem+".SHP"] = sprite(main, width, height)
        art += f"[{stem}]\nFoundation={SIZES.get(role, '2x2')}\n"
        if role in ("Revenue", "Clinic", "Garage"):
            continue
        stages = stem + "UP" if build else "BUILDUP"
        if build:
            files[stages+".SHP"] = sprite(build, width, height)
        art += f"Buildup={stages}\nCameo={stem}IC\n"
        files[stem+"IC.SHP"] = sprite_icon(main[0].body, width)

    for role, stem in INFANTRY.items():
        action = unit_art.draw(1, "Ready", 0, role == "Fixer")
        files[stem+"IC.SHP"] = sprite_icon(action.body, unit_art.SIZE)
    parts = (*rover_model.parts(), *fleet_models.parts(), unit_art.twin())
    for stem in (*VEHICLES.values(), *AIRCRAFT.values()):
        sub = [p for p in parts if p[0] in (stem, stem+"TUR", stem+"BARL")]
        files[stem+"IC.SHP"] = model_icon(sub)
        if stem in VEHICLES.values():
            art += f"[{stem}]\nVoxel=yes\n"
    for stem in (*INFANTRY.values(), *VEHICLES.values(), *AIRCRAFT.values()):
        header = f"[{stem}]\n"
        art = art.replace(header, header+f"Cameo={stem}IC\n")

    def ini(text):
        return text.replace("\n", "\r\n").encode("ascii")

    rules, choices = "", "[UnitArt]\n"
    for group, entries in (("Building", BUILDINGS), ("Infantry", INFANTRY),
                           ("Vehicle", VEHICLES), ("Aircraft", AIRCRAFT)):
        rules += f"[{group}Types]\n"
        for i, (role, name) in enumerate(entries.items(), 1):
            rules += f"{i}={name}\n"
            choices += f"{role}={name}\n"
    rules += "[ROVER]\nTurret=yes\n[SKIFF]\nTurret=yes\n"
    files["RULES.INI"] = ini(rules)
    files["ART.INI"] = ini(art)
    files["TRIALART.INI"] = ini(choices)
    return files


def write(folder):
    folder = Path(folder)
    if folder.exists():
        raise FileExistsError(f"destination already exists: {folder}")
    files = pack_art()
    folder.mkdir(parents=True, exist_ok=False)
    for name, data in files.items():
        with (folder/name).open("xb") as out:
            out.write(data)


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description="Create a new trial art directory with all nineteen roles.")
    parser.add_argument("folder", type=Path)
    args = parser.parse_args()
    try:
        write(args.folder)
    except (ValueError, OSError) as error:
        parser.error(str(error))
