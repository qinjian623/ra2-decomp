#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Report local graphics and media without starting a game or unpacking files."""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from bootstrap_test import archive, fixtures  # noqa: E402


def inspect(exe, game, language="en"):
    env = dict(os.environ, HOME=str(game.parent), XDG_CONFIG_HOME=str(game.parent / "config"),
               XDG_DATA_HOME=str(game.parent / "data"), RA2_CONFIG_READONLY="1")
    for var in ("WAYLAND_DISPLAY", "DISPLAY", "SDL_VIDEO_DRIVER"):
        env.pop(var, None)
    run = subprocess.run([exe, "--game-dir", game, "--language", language, "--list-resources"],
                         cwd=game.parent, env=env, timeout=15, text=True, capture_output=True)
    assert run.returncode == 0 and "Sanitizer" not in run.stderr, run.stderr[-700:]
    rows = {}
    for line in run.stdout.splitlines():
        name, status, group, source = line.split("\t")
        assert name and group and name not in rows, line
        assert str(game.parent) not in line
        rows[name] = (status, group, source)
    return rows


def check(exe, folder):
    game = folder / "游戏 资源"
    game.mkdir()
    rows = inspect(exe, game)
    assert rows["RA2MD.MIX"] == ("Not found", "Expansion", "-")
    assert rows["MOVMD0[0-3].MIX"] == ("Not found", "Movies", "-")
    assert rows["MNSCRNL.SHP"] == ("Not found", "Interface images", "-")
    assert not list(game.iterdir())
    fixtures(game)
    disc = game / "MiXFilES"
    disc.mkdir()
    (game / "mapsmd00.mix").rename(disc / "MapsMD02.Mix")
    (game / "thememd.mix").rename(disc / "ThemeMD.Mix")
    (disc / "Movmd03.mix").write_bytes(archive({"SAMPLE.VQA": b"movie"}))
    (game / "eXPandMD05.mix").write_bytes(archive({"ARTMD.INI": b"[Override]\nImage=Sample\n"}))
    (game / "cameo.mix").unlink()
    (game / "CameO.MiX").write_bytes(b"invalid archive")
    (disc / "aUdiOMD.mix").write_bytes(archive({"AUDIO.IDX": b"index", "AUDIO.BAG": b"sounds"}))
    (game / "audio.mix").write_bytes(archive({"AUDIO.BAG": b"separate"}))
    (game / "audio.Idx").write_bytes(b"loose")
    ai = game / "AiMd.InI"
    ai.write_bytes(b"; [General]\r\nName=Computer\r\n")
    rows = inspect(exe, game)
    for name in ("RA2MD.MIX", "EXPANDMD05.MIX", "CAMEOMD.MIX", "MIXFILES/THEMEMD.MIX",
                 "MIXFILES/MAPSMD02.MIX", "MIXFILES/MOVMD03.MIX", "MOVMD00.MIX", "MIXFILES/AUDIOMD.MIX"):
        assert rows[name][0] == "Readable" and rows[name][2] == ".", (name, rows.get(name))
    assert "MAPSMD0[0-3].MIX" not in rows and "THEMEMD.MIX" not in rows
    assert rows["CAMEO.MIX"][0] == "Read error"
    assert rows["AIMD.INI"] == ("Read error", "Expansion", ".")
    ai.write_bytes(b"; [Comment]\r\n[General]\r\nName=Computer\r\n")
    assert rows["AUDIO.MIX"][0] == rows["AUDIO.IDX + AUDIO.BAG"][0] == "Incomplete sound pair"
    assert rows["CACHEMD.MIX"] == ("Readable", "Game archives", "RA2MD.MIX")
    assert rows["ARTMD.INI"] == ("Readable", "Expansion", "EXPANDMD05.MIX")
    for item in ("MNSCRNL.SHP", "SHELL.PAL", "RA2MD.CSF"):
        assert rows[item][0] == "Readable" and rows[item][2] == "RA2MD.MIX:CACHEMD.MIX", rows[item]
    (game / "mNscrnl.shp").write_bytes(b"truncated")
    (game / "SheLL.pal").write_bytes(bytes([64]) * 768)
    (game / "aUdio.bag").write_bytes(b"loose")
    before = sorted(p.relative_to(game) for p in game.rglob("*"))
    old = game.stat().st_mode
    try:
        game.chmod(old & ~0o222)
        rows = inspect(exe, game)
        assert rows["MNSCRNL.SHP"] == ("Read error", "Interface images", ".")
        assert rows["SHELL.PAL"] == ("Read error", "Palettes", ".")
        assert rows["AIMD.INI"] == ("Readable", "Expansion", ".")
        assert rows["AUDIO.IDX + AUDIO.BAG"][0] == "Pair found"
        localized = inspect(exe, game, "zh")
        if localized["RA2MD.MIX"][1] != "Expansion":
            assert localized["MNSCRNL.SHP"] == ("读取失败", "界面图片", ".")
            assert localized["CACHEMD.MIX"] == ("可读取", "游戏资源包", "RA2MD.MIX")
    finally:
        game.chmod(old)
    assert sorted(p.relative_to(game) for p in game.rglob("*")) == before
    print("Resource list: nested art, overrides, incomplete pairs, mixed case and read-only folder OK")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 local library ") as directory:
        check(Path(sys.argv[1]).resolve(strict=True), Path(directory))
