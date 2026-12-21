#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Synthetic menu sheets, palette selection and fallback through the native dialogs."""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from outpost_art import shp  # noqa: E402
from startup_test import archive  # noqa: E402


def palette(r, g, b):
    return bytes([0,0,0, r,0,0, 0,g,0, 0,0,b]) + bytes(756)


def check(exe, root):
    game = root / "界面 图片"
    game.mkdir()
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy",
               RA2_CONFIG_READONLY="1", HOME=str(root), XDG_CONFIG_HOME=str(root / "config"),
               XDG_DATA_HOME=str(root / "data"))

    def run(*args):
        result = subprocess.run([exe, "--language", "en", "--game-dir", game, *args], env=env, cwd=root,
                                capture_output=True, text=True, timeout=35)
        log = result.stdout + result.stderr
        assert result.returncode == 0 and "Sanitizer" not in log, log[-600:]
        return log

    def menu(expected, buttons=True):
        log = run("--self-test", "--menu")
        notices = {s for s in log.splitlines() if s.startswith("ra2: menu buttons ")}
        painted = "ra2: menu buttons SDBTNANM.SHP 12x4 SDBTNANM.PAL, frames 2 and 4"
        assert notices == ({painted} if buttons else set()), (notices, log[-350:])
        rows = set(line for line in log.splitlines() if line.startswith("ra2: menu background "))
        assert rows == ({f"ra2: menu background {expected}"} if expected else set()), (rows, log[-350:])

    blank = bytes(640*480)
    small = bytearray(blank)
    small[240*640+320] = 2
    frame = bytes([1]) * (800*600)
    button = shp([bytes([1,2,3,3,2,1])],3,2)
    frames = [bytes([v])*48 for v in (1,1,2,1,3)]
    art = {"SDBTNANM.SHP": shp(frames,12,4), "SDBTNANM.PAL": palette(63,63,63),
           "MNSCRNL.SHP": shp([frame],800,600), "MNSCRNS.SHP": shp([small],640,480),
           "MNBTTN.SHP": button, "SDTP.SHP": button, "SDBTNBKGD.SHP": button,
           "SHELL.PAL": palette(63,63,63), "SHELL2.PAL": palette(63,0,0),
           "MAINBTTN.PAL": palette(0,0,63), "UNITTEM.PAL": palette(0,0,0)}
    (game / "Ra2Md.MiX").write_bytes(archive({"CACHEMD.MIX": archive(art)}))
    catalog = run("--list-content")
    for name in art:
        if name.endswith(".SHP"):
            assert f"  {name}\n" in catalog, catalog[-400:]
    for file, colors in (("sDTP.shp","SHELL.PAL"), ("MNBTTN.SHP","MAINBTTN.PAL"),
                         ("sdBTNanm.shp","SDBTNANM.PAL"),
                         ("SDBTNBKGD.SHP","SHELL2.PAL")):
        assert f"colors {colors}" in run("--self-test", "--image", file)
    assert "colors UNITTEM.PAL" in run("--self-test", "--image", "MNBTTN.SHP", "--palette", "UNITTEM.PAL")
    menu("MNSCRNL.SHP 800x600 SHELL.PAL, center f800")
    # A damaged large override should not hide the small version. The small
    # test image has exactly one opaque pixel, at the expected scaled center.
    (game / "mnScrnL.shp").write_bytes(b"bad")
    menu("MNSCRNS.SHP 640x480 SHELL.PAL, center 07e0")
    (game / "SheLL.pal").write_bytes(bytes([64])*768)
    menu(None)
    (game / "SheLL.pal").unlink()
    (game / "mnscrns.shp").write_bytes(shp([blank],640,480))
    menu(None)
    # A partial button sheet must leave the dialog usable, including the
    # pressed state. Neither missing nor empty frames should be uploaded.
    override = game / "SdBtnAnm.shp"
    for data in (shp(frames[:4],12,4), shp(frames[:-1]+[bytes(48)],12,4),
                 art["SDBTNANM.SHP"][:-1]):
        override.write_bytes(data)
        menu(None, buttons=False)
    override.unlink()
    (game / "sdBTNaNm.pal").write_bytes(bytes([64])*768)
    menu(None, buttons=False)

    # The foreground can stop where the original side and lower strips
    # start. Verify the layout in source coordinates and when upscaled.
    (game / "sdBTNaNm.pal").unlink()
    def solid(w, h, index):
        return shp([bytes([index])*(w*h)],w,h)

    def border(main, lower, w, h, top, foot):
        (game / main).write_bytes(solid(w,h,1))
        (game / lower).write_bytes(solid(w,40,3))
        (game / "SDTP.SHP").write_bytes(solid(160,top,2))
        (game / "SDBTNBKGD.SHP").write_bytes(solid(160,55,1))
        (game / "SDBTM.SHP").write_bytes(solid(160,foot,2))
        (game / "Shell2.pal").write_bytes(bytes([0,0,0,0,0,63])+bytes(762))
        result = run("--self-test","--menu")
        assert f"menu background {main.upper()} {w}x{h} SHELL.PAL, center f800" in result, result[-500:]
        assert "menu edges 07e0 001f 001f 07e0" in result, result[-500:]

    border("mnScrnL.shp","LWSCRNL.SHP",640,560,43,7)
    (game / "mnScrnL.shp").write_bytes(b"unreadable")
    border("mnscrns.shp","LWSCRNS.SHP",480,440,32,8)
    # The empty button slots in frame 10 overlay the repeated strip.
    override.write_bytes(shp([bytes([1])*(12*55)]*11,12,55))
    assert "menu edges 07e0 f800 001f 07e0" in run("--self-test","--menu")
    print("Menu and viewer: local palettes, layered 800/640 backgrounds, buttons and fallback OK")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 menu art ") as work:
        check(Path(sys.argv[1]).resolve(strict=True), Path(work))
