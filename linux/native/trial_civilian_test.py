#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise movement, garrisoning and firing in a town beside a bridge."""
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from trial_high_bridge_test import make_field  # noqa: E402
from trial_overlays import overlay_data
from trial_terrain_test import theater
from mission_art import palette, shapes
from mission_test import to_ini
from production_mission_test import Sprite


def town():
    field = make_field(False, "water").split(b"[OverlayPack]", 1)[0]
    overlays = {(x, 57): (24, 0) for x in range(54, 62)}
    for x, y, kind in ((40, 50, 102), (75, 78, 27)):
        overlays.update({(x+i, y+j): (kind, 8) for i in range(3) for j in range(2)})
    # The last three trees collide with the ore, bridge and starting point.
    # The second home is partially damaged. Leave non-neutral structures out.
    return field + overlay_data(overlays) + b"""[Terrain]
48044=TREE01
45047=tree10
52050=TIBTRE02
50040=TREE03
56058=TREE04
44044=TREE12
49044=SIGN01
[Structures]
0=Neutral,CAHSE01,256,50,46,0,None,0,0,1,0,0,None,None,None,0,0
1=Neutral,CAHSE02,192,52,51,0,None,0,0,1,0,0,None,None,None,0,0
2=TeamA,CAHSE02,256,46,52,0,None,0,0,1,0,0,None,None,None,0,0
"""


def empty_frame(sheet, index):
    # Empty SHP directory entry, including zero width, height and offset.
    start = 8 + index * 24
    return sheet[:start] + bytes(24) + sheet[start+24:]


def scenery(root, *, classic, alternate=False):
    # Use different colours at the same indices in the two local palettes.
    for name, colors in (("ISOTEM", (30, 12, 6, 59, 23, 9, 50, 9, 46, 9, 50, 49)),
                         ("UNITTEM", (22, 8, 3, 21, 26, 58, 62, 51, 14, 61, 13, 9))):
        table = bytearray(palette())
        table[600:612] = bytes(colors[::-1] if alternate else colors)
        (root / f"{name}.PAL").write_bytes(table)

    # Both rules and art can rename an image. Only the MD pair points to
    # three usable trees and two matching foundations.
    suffix = ".INI" if classic else "MD.INI"
    (root / ("RULES" + suffix)).write_bytes(to_ini(f"""[TREE01]
Image=GROVE
[TREE10]
Image=PLUM
[TIBTRE02]
Image={'SNAG' if classic else 'ELM'}
[CAHSE01]
Image=CAHUT
[CAHSE02]
Image=CASHED
"""))
    (root / ("ART" + suffix)).write_bytes(to_ini(f"""[GROVE]
Image=COPPER
Theater=yes
[PLUM]
Theater=no
[SNAG]
Theater=yes
[ELM]
Theater=yes
[CAHUT]
NewTheater=yes
Foundation=2x2
[CASHED]
NewTheater=yes
Foundation={'3x2' if classic else '2x2'}
"""))

    for i, name in enumerate(("COPPER.TEM", "PLUM.SHP", "ELM.TEM")):
        tree, shadow = Sprite(48, 96), Sprite(48, 96)
        tree.fill(22, 18, 4, 31, 200)
        for x, y in ((16, 26), (31, 26), (24, 15)):
            tree.disk(x, y, 12, 201 + i)
        shadow.disk(28, 48, 14, 1)
        sheet = shapes(48, 96, [tree.pixels, shadow.pixels])
        (root / name).write_bytes(empty_frame(sheet, 1) if i == 0 else sheet)
    (root / "SNAG.TEM").write_bytes((root / "ELM.TEM").read_bytes()[:32])

    # Temperate artwork for one house, generic artwork for the other.
    for i, name in enumerate(("CTHUT.SHP", "CGSHED.SHP")):
        frames = []
        for damaged in (False, True):
            house = Sprite(120, 136)
            house.block(2, 2, 26, 26, 0, 25 if damaged else 38,
                        203 if damaged else 201 + i, 200, 202 - i)
            frames.append(house.pixels)
        shadow = Sprite(120, 136)
        shadow.block(2, 2, 27, 27, 0, 0, 1)
        # The first house lacks a damaged shadow, the other an intact one.
        sheet = shapes(120, 136, frames + [shadow.pixels] * 2)
        (root / name).write_bytes(empty_frame(sheet, 3 - i))


def check(exe, root):
    script = Path(__file__).resolve().with_name("mission_test.py")
    theater(root)
    field = root / "Trial town.map"
    data = town()
    field.write_bytes(data)
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy",
               RA2_CONFIG_READONLY="1", XDG_CONFIG_HOME=str(root / "config"), XDG_DATA_HOME=str(root / "data"))

    def run(*args, board=field, expected="OK", rejected=False, art=None, **settings):
        command = [sys.executable, script, "--interactive", exe, "--battlefield", board, "--self-test", *args]
        proc = subprocess.run(command, cwd=root, env=dict(env, **settings), stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, timeout=140, errors="replace", text=True)
        text = proc.stdout
        if (proc.returncode != (2 if rejected else 0) or expected not in text or
                any(msg in text for msg in ("runtime error:", "Sanitizer", "Traceback"))):
            raise AssertionError(f"{args} returned {proc.returncode}, expected {expected}\n{text[-1800:]}")
        if board == field:
            assert "3 trees and 2 shelters, 3 skipped" in text and "8 high bridge spans" in text
            if "--base-battle" in args:
                assert "12 of 12 map deposits, 6 rich, 96 ore units" in text
        if art is not None:
            drawn = re.search(r"ra2: drew (\d+) local trees and (\d+) local shelters", text)
            if art == (0, 0):
                assert "ra2: local scenery for " not in text and not drawn, text[-1800:]
            else:
                trees, homes = art
                assert f"ra2: local scenery for {trees} trees and {homes} shelters" in text, text[-1800:]
                assert drawn and all(int(count) > 0 for count in drawn.groups()), text[-1800:]
        print(*args, expected, flush=True)
        return text.splitlines()

    scenery(root, classic=True)
    # A damaged type-named image must not hide the valid COPPER alias.
    original, alias = root / "TREE01.TEM", root / "COPPER.TEM"
    original.write_bytes(empty_frame(alias.read_bytes(), 0))
    # The map supplies two trees and one shelter. Only its truncated SNAG
    # and wrong-sized CASHED should use the other directory's art and palettes.
    game = root / "额外图像"
    game.mkdir()
    scenery(game, classic=False, alternate=True)
    mixed = run("--base-battle", "--game-dir", game, RA2_TEST_NEUTRAL="1", art=(3, 2),
                expected="garrison, fire, exit, cleared tree and two restores OK")
    assert mixed.count("ra2: 2 additional scenery images from game directory") == 1
    # With both directories the same, invalid sheets must still be skipped.
    partial = run("--base-battle", "--air-support", "--side", "blue", expected="mining and AI attack OK")
    assert "ra2: local scenery for 2 trees and 1 shelters" in partial
    scenery(root, classic=False)
    # A loose map can use the art from --game-dir without a local INI or TMP.
    external = root / "地图 目录" / field.name
    external.parent.mkdir()
    external.write_bytes(data)
    # TerrainTypeClass::Init looks for TREE01.TEM even when the INIs say
    # TREE01 -> GROVE -> COPPER. Leave only the type name for this run.
    alias.replace(original)
    run("--skirmish", "--game-dir", root, board=external, art=(3, 2),
        expected="camera, orders, save, load and result OK")
    original.rename(alias)
    # Keep the original map out of a recording. A changed obstacle must
    # invalidate matching, even if both maps have the same height field.
    record = root / "Town.rec"
    different = root / "Another town.map"
    different.write_bytes(data.replace(b"45047=tree10", b"45048=tree10"))
    captured = run("--base-battle", "--record-file", record, art=(3, 2), expected="step ")
    # Keep terrain, palettes and both INI pairs identical. The replay and
    # disk save must match even if the optional sprite sheets disappear.
    for name in ("COPPER.TEM", "PLUM.SHP", "ELM.TEM", "CTHUT.SHP", "CGSHED.SHP"):
        (root / name).unlink()
    played = run("--replay-file", record, art=(0, 0), expected="step ")
    frames = [line for line in captured if line.startswith("step ")]
    assert len(frames) > 35 and frames == [line for line in played if line.startswith("step ")]
    run("--replay-file", record, board=different, expected="same battlefield and trial rules", rejected=True)
    assert field.read_bytes() == data and data not in record.read_bytes()
    frames = []
    for operation in ("write", "read"):
        scenery(root, classic=False)
        if operation == "write":
            # Empty bodies are not empty masks. Check the damaged body too.
            for name, index in (("COPPER.TEM", 0), ("PLUM.SHP", 0), ("CTHUT.SHP", 1)):
                leaf = root / name
                leaf.write_bytes(empty_frame(leaf.read_bytes(), index))
            # Both last shadows are nonempty. Truncating either must reject
            # the whole sheet even if its first frame is perfectly usable.
            for name in ("ELM.TEM", "CGSHED.SHP"):
                leaf = root / name
                leaf.write_bytes(leaf.read_bytes()[:-1])
        lines = run("--base-battle", RA2_TEST_TRIAL_STORE=operation, RA2_CONFIG_READONLY="0",
                    art=(0, 0) if operation == "write" else (3, 2), expected=f"disk test {operation} OK")
        frames.append([line for line in lines if line.startswith("disk frame ")])
    assert len(frames[0]) == 35 and frames[0] == frames[1]
    run("--base-battle", board=different, RA2_TEST_TRIAL_STORE="missing", RA2_CONFIG_READONLY="0",
        expected="disk test missing OK")


if __name__ == "__main__":
    with TemporaryDirectory() as folder:
        check(Path(sys.argv[1]).resolve(), Path(folder))
