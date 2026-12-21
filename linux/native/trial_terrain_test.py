#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the trial on both sides of a river with and without a crossing."""
import os
from pathlib import Path
import re
from struct import pack
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from base_map_test import plateau  # noqa: E402
from trial_overlays import overlay_section
from bootstrap_test import archive
from lan_view_test import play
from map_view_test import block
from skirmish_map import terrain
from tiles_test import tmp, record
from mission_art import tile


def make_map(case, vertical=False):
    cells = bytearray()
    for x in range(1, 125):
        for y in range(1, 125):
            if not (65 <= x + y <= 184 and abs(x - y) < 64):
                continue
            kind = 0
            if 55 <= x <= 60:
                if case == "open" and 54 <= y < 65:
                    kind = 3
                else:
                    kind = 2 if case == "rock" else 1
            if case == "open" and (x, y) in ((45, 50), (75, 74)):
                kind = 5  # A standard ramp can hold either kind of ore.
            if (x, y) == (66, 52):
                kind = 2
            if 68 <= x <= 69 and 55 <= y <= 62:
                kind = 4
            if case == "spawn" and (x, y) == (44, 44):
                kind = 1
            i, j = (y, x) if vertical else (x, y)
            cells += pack("<HHIBBB", i, j, kind, 0, 0, 0)
    cells += bytes(4)
    packed = b"".join(block(cells[i:i+8192]) for i in range(0, len(cells), 8192))
    field = plateau().split(b"[IsoMapPack5]")[0] + terrain(packed)
    if case != "open":
        return field
    types, amounts = bytearray([255]) * 512**2, bytearray(512**2)
    for x, y, kind, n in ((45, 50, 102, 7), (75, 74, 27, 9)):
        for i in range(3):
            for j in range(2):
                cell = x + i + (y + j) * 512
                types[cell], amounts[cell] = kind, n
    # Leave out water, the yard foundation, unrelated overlays and bad amounts.
    for x, y, kind, n in ((55, 51, 102, 5), (44, 44, 27, 6), (51, 51, 201, 4), (66, 58, 102, 255)):
        types[x + y * 512], amounts[x + y * 512] = kind, n
    return field + overlay_section(b"OverlayPack", types) + overlay_section(b"OverlayDataPack", amounts)


def theater(root, art=False):
    info = b"[TileSet0000]\r\nFileName=Ground\r\nTilesInSet=6\r\n"
    tiles = {f"ground{i:02}.tem": tmp(record(1, kind=kind))
             for i, kind in enumerate([0, 9, 7, 11, 14], 1)}
    tiles["ground06.tem"] = tmp(record(1, ramp=1))
    if art:
        # A local ISO palette with distinct grass, water, rock, road and rough
        # ranges. The game should not need it to simulate the same field.
        palette = bytearray(768)
        for n, (red, green, blue) in enumerate(((21, 39, 20), (9, 27, 47), (40, 20, 15),
                                                 (46, 39, 27), (32, 32, 20), (20, 36, 17))):
            start = n * 8
            for level in range(1, 7):
                idx = (start + level) * 3
                palette[idx:idx+3] = bytes(c + (level-4)*2 for c in (red, green, blue))
            name = f"ground{n+1:02}.tem"
            pixels = bytes(start + value for value in tile(7+n)[52:])
            tiles[name] = tiles[name][:-900] + pixels
        tiles["ground03.tem"] = tmp(record(19, kind=7, depth=1, extra=bytes([22]) * 64))
        tiles["isotem.pal"] = palette
    (root / "temperat.mix").write_bytes(archive({"TemperatMD.ini": info, **tiles}))


def check(exe, root):
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
               SDL_AUDIO_DRIVER="dummy", RA2_CONFIG_READONLY="1", RA2_TEST_RIVER="1")
    script = Path(__file__).resolve().with_name("mission_test.py")
    theater(root, art=True)
    for case in ("water", "rock", "spawn", "open"):
        field = root / f"{case}.map"
        field.write_bytes(make_map(case))
        for mode in ("--skirmish", "--base-battle"):
            command = [sys.executable, script, "--interactive", exe, mode, "--battlefield", field, "--self-test"]
            result = subprocess.run(command, cwd=root, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                    timeout=125, errors="replace", text=True)
            text = result.stdout
            if case == "open":
                expected = "OK"
            elif case == "spawn" and mode == "--skirmish":
                expected = "passable ground at both"
            else:
                expected = "no land route"
            if (result.returncode != (0 if case == "open" else 2) or expected not in text or
                    "7620 of 7620 cells have TMP terrain properties" not in text or
                    "Sanitizer" in text or "runtime error" in text):
                raise AssertionError(f"{case} {mode} expected {expected}, got {result.returncode}\n{text[-2000:]}")
            if case == "open":
                assert "terrain art for 7620 cells" in text and re.search(r"drew [1-9]\d* local terrain tiles", text), text[-1000:]
            if mode == "--base-battle" and case == "open":
                for marker in ("12 of 13 map deposits, 6 rich, 96 ore units", "base field ore 96 at frame 4",
                               "river and road verified"):
                    if marker not in text:
                        raise AssertionError(f"missing {marker} after loading\n{text[-1200:]}")
            print(f"{case} {mode}: {expected}", flush=True)
    # The map picker supplies absolute filenames. A separate game directory
    # must give both the simulation and the renderer the very same tiles.
    # Only the nested expansion holds the catalog, palette and slopes. The
    # base package has a conflicting flat tile instead of the river water.
    game = root / "只读地形"
    game.mkdir()
    package = game / "Ra2.mix"
    contents = archive({"tempmd.mix": (root / "temperat.mix").read_bytes(),
                        "temperat.mix": archive({"ground02.tem": tmp(record(1, kind=0))})})
    package.write_bytes(contents)
    package.chmod(0o444)
    external = root / "地图 目录"
    external.mkdir()
    for case in ("water", "open"):
        field = external / f"{case}.map"
        field.write_bytes((root / field.name).read_bytes())
        mode = game.stat().st_mode
        game.chmod(0o555)
        try:
            result = subprocess.run([sys.executable, script, "--interactive", exe, "--base-battle",
                                     "--game-dir", game, "--battlefield", field, "--self-test"],
                                    cwd=external, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                    timeout=125, errors="replace", text=True)
        finally:
            game.chmod(mode)
        assert list(game.iterdir()) == [package] and package.read_bytes() == contents
        text = result.stdout
        assert "7620 of 7620 cells have TMP terrain properties" in text, text[-1000:]
        if case == "water":
            assert result.returncode == 2 and "no land route" in text, text[-1000:]
        else:
            assert result.returncode == 0 and "river and road verified" in text, text[-1200:]
            assert "base field ore 96 at frame 4" in text, text[-1000:]
            assert "terrain art for 7620 cells" in text and re.search(r"drew [1-9]\d* local terrain tiles", text)
        print(f"separate terrain directory: {case} OK", flush=True)
    crossing = root / "open.map"
    missing = root / "no palette"
    missing.mkdir()
    theater(missing)
    other = missing / crossing.name
    other.write_bytes(crossing.read_bytes())
    play(exe, root, (crossing, other), bases=True)
    assert "terrain art for 7620 cells" in (root / "zh").read_text()
    assert "using generated tiles" in (root / "en").read_text()


if __name__ == "__main__":
    with TemporaryDirectory() as folder:
        check(Path(sys.argv[1]).resolve(), Path(folder))
