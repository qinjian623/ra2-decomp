#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check SED parsing alone, or also engine exports when given the ra2 executable."""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from map_seed import encode, generated_name, generated_settings, load  # noqa: E402


# The original small land template, independent of the encoder under test.
LAND = (b"[RandomMap]\r\nWidth=0\r\nHeight=0\r\nNumPlayers=2\r\nSeed=123\r\n"
        b"MapType=3\r\nTheater=0\r\nTime=0\r\nRegionSize=0\r\nRuggedness=0\r\n"
        b"Accessibility=100\r\nWaterAmount=0\r\nTiberium=40\r\nTiberiumLayout=0\r\n"
        b"Vegetation=0\r\nUrbanPresence=0\r\nResources=1\r\n")


def reject(reason, function, *args):
    try:
        function(*args)
    except ValueError as error:
        assert reason.lower() in str(error).lower(), (reason, str(error))
    else:
        raise AssertionError(f"accepted invalid {reason}: {args}")


def module(root):
    path = root / "地图 设置.SeD"
    for settings, name in (([2, 0, 0, 0, 40], "Field-2P-0.map"),
                           ([4, 12, 1, 2, 0], "Field-4P-12-Lake-Large-Ore0.map"),
                           ([8, 65535, 2, 3, 100], "Field-8P-65535-Islands-Huge-Ore100.map")):
        assert generated_name(*settings) == name
        assert generated_settings(name) == settings
    for name in ("../Field-4P-2.map", "Field-4P-02.map", "Field-2P-65536.map", "Field-4P-2-Ore40.map",
                 "Field-4P-2-Ore101.map", "Field-5P-0-Small.map", "Field-8P-2.map:other.map"):
        assert generated_settings(name) is None
    assert encode(2, 123) == LAND
    assert encode(2, 123, "lake") == LAND.replace(b"WaterAmount=0", b"WaterAmount=15")
    islands = LAND.replace(b"MapType=3", b"MapType=0").replace(b"WaterAmount=0", b"WaterAmount=100")
    assert encode(2, 123, "islands") == islands
    for water in (None, "lake", "islands"):
        for size, ore in enumerate((0, 1, 40, 100)):
            settings = (2 + 2 * size, (0, 1, 123, 65535)[size], water, size, ore)
            path.write_bytes(encode(*settings))
            assert load(path) == settings

    decorated = (b"\xef\xbb\xbf; Original-style label\n\n" + LAND.lower().replace(b"\r\n", b"\n")
                 .replace(b"seed=123", b"  Seed  =  123  ; seed number")
                 + b"\n# ignored\nDescription=6d4b,8bd5,d83d,dcc1,\n")
    path.write_bytes(decorated)
    assert encode(*load(str(path))) == LAND
    assert path.read_bytes() == decorated

    for old, new, field in (
            (b"[RandomMap]", b"[Other]", "RandomMap"),
            (b"Height=0", b"Height=2", "Height"),
            (b"NumPlayers=2", b"NumPlayers=1", "NumPlayers"),
            (b"Seed=123", b"Seed=65536", "Seed"),
            (b"Seed=123", b"Seed=1.5", "Seed"),
            (b"Seed=123", b"", "Seed"),
            (b"Tiberium=40", b"Tiberium=101", "Tiberium"),
            (b"MapType=3", b"MapType=0", "WaterAmount"),
            (b"WaterAmount=0", b"WaterAmount=16", "MapType"),
            (b"Theater=0", b"Theater=1", "Theater"),
            (b"Ruggedness=0", b"Ruggedness=50", "Ruggedness"),
            (b"Resources=1", b"Resources=0", "Resources")):
        path.write_bytes(LAND.replace(old, new))
        reject(field, load, path)
    for extra, reason in ((b"seED=123", "duplicate"), (b"[randommap]", "RandomMap"),
                          (b"MapFile=other.map", "MapFile"), (b"[Triggers]\n1=other", "RandomMap"),
                          (b"\0", "text"), (b";" * 65536, "64 KiB")):
        path.write_bytes(LAND + extra)
        reject(reason, load, path)
    for reason, args in (("NumPlayers", (9, 0)), ("Seed", (2, -1)), ("Seed", (2, True)),
                         ("water", (2, 0, "river")), ("Width", (2, 0, None, 4)),
                         ("Tiberium", (2, 0, None, 3, -1))):
        reject(reason, encode, *args)
    pipe = root / "管道.sed"
    os.mkfifo(pipe)
    reject("regular file", load, pipe)
    from random_map import publish
    fresh = root / "新地图.map"
    busy = root / "冲突.sed"
    busy.write_bytes(b"existing seed")
    before = set(root.iterdir())
    try:
        publish([(fresh, b"map"), (busy, b"new seed")])
    except FileExistsError:
        pass
    else:
        raise AssertionError("published files over an existing SED")
    assert set(root.iterdir()) == before and busy.read_bytes() == b"existing seed"
    print("ra2: SED template, settings and unsupported input OK")


def application(exe, root):
    game = root / "空目录"
    game.mkdir()
    env = dict(os.environ, HOME=str(root), XDG_DATA_HOME=str(root / "data"),
               XDG_CONFIG_HOME=str(root / "cfg"), SDL_VIDEO_DRIVER="dummy",
               SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy", RA2_CONFIG_READONLY="1")

    def export(target, *args, error=False):
        command = [exe, "--game-dir", game, "--mission-test", "--export-map", target, *args]
        result = subprocess.run(command, cwd=root, env=env, timeout=120, text=True,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        log = result.stdout
        if (result.returncode != (2 if error else 0) or
                any(text in log for text in ("Traceback", "Sanitizer", "runtime error:"))):
            raise AssertionError(f"{command} returned {result.returncode}\n{log[-1500:]}")
        return log

    field, seed = root / "大地图.map", root / "配置 文件.SED"
    log = export(field, "--players", "4", "--seed", "0", "--map-size", "huge",
                 "--ore-density", "73", "--save-seed", seed)
    assert "generated 80 x 80 battlefield for 4 players" in log, log[-700:]
    assert seed.read_bytes() == encode(4, 0, None, 3, 73)
    same, copy = root / "相同.yrm", root / "copy.sed"
    export(same, "--seed-file", seed, "--save-seed", copy)
    assert same.read_bytes() == field.read_bytes() and copy.read_bytes() == seed.read_bytes()

    # The original two-island seed 123 rejects a blocked dock. The file
    # must hold the successful seed, so re-importing needs no retries.
    islands, actual = root / "群岛.map", root / "群岛.sed"
    log = export(islands, "--players", "2", "--seed", "123", "--islands", "--save-seed", actual)
    accepted = load(actual)
    assert accepted == (2, accepted[1], "islands", 0, 40) and accepted[1] > 123, accepted
    assert f"wrote 2-player map with seed {accepted[1]}" in log, log[-700:]
    other = root / "同一群岛.mpr"
    log = export(other, "--seed-file", actual)
    assert "trying seed" not in log and other.read_bytes() == islands.read_bytes(), log[-700:]

    missing, unused = root / "bad.map", root / "unused.sed"
    for args in (("--seed", "0"), ("--players", "2"), ("--lake",),
                 ("--map-size", "small"), ("--ore-density", "40")):
        export(missing, "--seed-file", seed, *args, error=True)
        assert not missing.exists()
    for args in (("--ore-density", "-1"), ("--ore-density", "101"), ("--map-size", "unknown")):
        export(missing, *args, "--save-seed", unused, error=True)
        assert not missing.exists() and not unused.exists()
    export(missing, "--save-seed", "seed.txt", error=True)
    assert not missing.exists() and not (game / "seed.txt").exists()
    bad = root / "unsupported.sed"
    bad.write_bytes(LAND.replace(b"Theater=0", b"Theater=1"))
    log = export(missing, "--seed-file", bad, "--save-seed", unused, error=True)
    assert "Theater" in log and not missing.exists() and not unused.exists(), log[-700:]
    export(missing, "--seed", "1", "--save-seed", seed, error=True)
    export(field, "--seed", "1", "--save-seed", unused, error=True)
    assert not missing.exists() and not unused.exists()
    assert field.read_bytes() == same.read_bytes() and seed.read_bytes() == copy.read_bytes()
    assert not list(game.iterdir())
    print("ra2: generated SED export, retry, import and existing files OK")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 sed ") as folder:
        module(Path(folder))
    if len(sys.argv) > 1:
        with TemporaryDirectory(prefix="ra2 sed app ") as folder:
            application(Path(sys.argv[1]).resolve(strict=True), Path(folder))
