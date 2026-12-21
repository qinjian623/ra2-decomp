# SPDX-License-Identifier: GPL-3.0-or-later
"""Export a playable generated battlefield using the engine's .SED reader."""
import os
from pathlib import Path
from random import SystemRandom
from struct import pack
import subprocess
from tempfile import TemporaryDirectory

from base_map import ferry_route, harbor, install_ore, plan
from file_output import write_group as publish
from skirmish_map import MapReader, read_field
from base_mission_test import base_fixtures
from mission_test import to_ini
import map_seed
from tiles_test import record, tmp


def surface(kind, color):
    # The TMP height is relative to the current cell. Bank generation
    # may place the same tile in both passes, so these must stay flat.
    data = bytearray(record(1, depth=0, kind=kind))
    data[40] = 0
    data[43:49] = bytes(color) * 2
    return bytes(data)


def fixtures(root, players, seed, water=None, size=0, ore=40):
    base_fixtures(root, players)
    # The original generator uses overlay numbers, including rocks above
    # the ore and bridge ranges. Reserve them even on an empty theater.
    install_ore(root, {})
    rules = root / "rulesmd.ini"
    text = rules.read_text(encoding="ascii")
    end = "146=Stone146\n"
    text = text.replace(end, end + "".join(f"{i}=Rock{i}\n" for i in range(147, 256)), 1)
    rules.write_bytes(to_ini(text))
    (root / "MISSION.SED").write_bytes(map_seed.encode(players, seed, water, size, ore))
    (root / "RMGMD.INI").write_bytes(to_ini("""[General]
RMGMinimumTiberium=5
RMGMaximumTiberium=15
MaxTrees=0
RMGVegetationMinimums=0,0,0,0
RMGVegetationMaximums=0,0,0,0
RMGLevelLightSettings=0,0,0,0
TemperateAmbientLight=100,100,100,100
TemperateAmbientRed=100,100,100,100
TemperateAmbientGreen=100,100,100,100
TemperateAmbientBlue=100,100,100,100
"""))
    # Keep these tile ranges in sync with Landscape::water and beach.
    (root / "TemperatMD.ini").write_bytes(to_ini("""[General]
ClearTile=0
WaterSet=1
ShorePieces=2
GreenTile=0
RoughTile=0
SandTile=0
[TileSet0000]
FileName=Ground
TilesInSet=1
RequiredForRMG=yes
[TileSet0001]
FileName=Sea
TilesInSet=14
RequiredForRMG=yes
[TileSet0002]
FileName=Sand
TilesInSet=42
RequiredForRMG=yes
"""))
    (root / "ground01.tem").write_bytes(tmp(surface(0, (48, 90, 63))))
    sea = tmp(surface(9, (29, 68, 110)))
    for i in range(1, 15):
        (root / f"sea{i:02}.tem").write_bytes(sea)
    bank = surface(10, (154, 139, 92))
    # Each synthetic bank covers one dry cell. Empty positions at the
    # top and left account for the engine's ShorePieceOffsets table.
    sizes = ((1, 2), (1, 2), (1, 2), (1, 2), (1, 3), (2, 3), (2, 2),
             (2, 2), (2, 1), (2, 1), (2, 1), (2, 1), (3, 2), (3, 1),
             (2, 1), (2, 1), (1, 1), (1, 1), (1, 1), (1, 1), (1, 1),
             (2, 1), (1, 1), (1, 1), (1, 1), (1, 1), (1, 1), (1, 1),
             (1, 2), (1, 1), (1, 2), (1, 2), (2, 2), (2, 2), (2, 1),
             (2, 1), (1, 1), (1, 1), (1, 2), (1, 2), (1, 1), (1, 1))
    for i, (width, height) in enumerate(sizes, 1):
        count = width * height
        head = pack("<4I", width, height, 60, 30) + bytes(4 * (count - 1)) + pack("<I", 16 + 4 * count)
        (root / f"sand{i:02}.tem").write_bytes(head + bank)


def check_water(root, runner, field, players, water):
    # A failed attempt can leave a terrain binding. Each retry gets a fresh directory.
    with TemporaryDirectory(dir=root) as folder:
        data = read_field(Path(folder), MapReader(runner, field.parent), str(field))
    dims, points, tiles, _, extra, minerals, spans, _ = data
    if len(points) != players or not all(p[2] for p in points):
        raise ValueError("invalid starting points on the generated map")
    positions = [p[:2] for p in points]
    islands = water == "islands"
    # Keep the original two-player seed sequence: both initial sites have
    # to work without moving them towards water. On larger maps use the
    # same coastal placements as the corresponding naval battle.
    ports = extra if islands and players > 2 else None
    sites, ore, _, regions = plan(dims, tiles, positions, minerals, spans, air=islands, naval_tiles=ports)
    if islands:
        if regions != players:
            raise ValueError(f"only {regions} separate land areas for {players} players")
        ferry_route(dims, tiles, extra, sites, ore)
        print(f"ra2: {regions} separate starting islands", flush=True)
    else:
        site = harbor(dims, tiles, extra, sites, ore)
        if not site:
            raise ValueError("no navigable lake near a base")
        print(f"ra2: lake base {site[0]}, dock {site[1]}, open water {site[2]}", flush=True)


def export(root, runner, output, players, seed, water=None, *, size=0, ore=40, save_seed=None):
    if output.suffix.lower() not in (".map", ".mpr", ".yrm") or ":" in str(output):
        raise ValueError("expected a new .map, .mpr or .yrm file")
    if output.exists() or output.is_symlink():
        raise ValueError(f"map already exists: {output}")
    if not output.parent.is_dir():
        raise ValueError(f"map directory not found: {output.parent}")
    if save_seed is not None:
        if save_seed.suffix.lower() != ".sed" or ":" in str(save_seed):
            raise ValueError("expected a new .sed file")
        if save_seed.exists() or save_seed.is_symlink():
            raise ValueError(f"seed file already exists: {save_seed}")
        if not save_seed.parent.is_dir():
            raise ValueError(f"seed directory not found: {save_seed.parent}")
    if seed is None:
        seed = SystemRandom().randrange(65536)
    if not 0 <= seed <= 65535:
        raise ValueError("--seed must be between 0 and 65535")
    fixtures(root, players, seed, water, size, ore)
    env = dict(os.environ, RA2_TRIAL_PLAYERS=str(players), RA2_CONFIG_READONLY="1",
               RA2_RANDOM_WATER="1" if water else "0",
               SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    field = root / "RANDOM.MAP"
    # The generator can connect two starts or cut a lake off at the map
    # edge. Retry in a fixed order so the requested seed stays reproducible.
    config = root / "MISSION.SED"
    for attempt in range(24 if water == "islands" else 8):
        actual = (seed + attempt) % 65536
        if attempt:
            field.unlink(missing_ok=True)
            config.write_bytes(map_seed.encode(players, actual, water, size, ore))
            print(f"ra2: trying seed {actual} for {water}", flush=True)
        result = subprocess.run([*runner, "--generate-battlefield"], env=env, cwd=root, timeout=60)
        if result.returncode:
            raise ValueError(f"map generation failed for seed {actual}, {players} players")
        data = field.read_bytes()
        if not all(s in data for s in (b"[Waypoints]", b"[IsoMapPack5]", b"[PreviewPack]", b"[OverlayPack]")):
            raise ValueError("incomplete battlefield")
        if not water:
            break
        try:
            check_water(root, runner, field, players, water)
        except ValueError as error:
            print(f"ra2: unsuitable starting points: {error}", flush=True)
            continue
        break
    else:
        raise ValueError(f"no usable shore for {players} players near seed {seed}")
    files = [(output, data)]
    if save_seed is not None:
        files.append((save_seed, map_seed.encode(players, actual, water, size, ore)))
    publish(files)
    if save_seed is not None:
        print(f"ra2: wrote seed {actual} to {save_seed}")
    print(f"ra2: wrote {players}-player map with seed {actual} to {output}")
