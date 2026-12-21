#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check local images in both sidebars and across machines and saves."""
import os
from pathlib import Path
import re
from struct import pack
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from bootstrap_test import archive  # noqa: E402
import mission_test  # noqa: E402
from outpost_art import write  # noqa: E402


def check(exe, root):
    game = root / "建筑 样例"
    game.mkdir()
    write(game)
    env = dict(os.environ, HOME=str(root), XDG_CONFIG_HOME=str(root/"config"), XDG_DATA_HOME=str(root/"data"),
               SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy",
               RA2_CONFIG_READONLY="0")
    for key in ("RA2_TEST_TRIAL_STORE", "RA2_TEST_SLOT", "RA2_TEST_REPLAY_EXIT"):
        env.pop(key, None)

    def run(*args, **changes):
        cmd = [sys.executable, mission_test.__file__, "--interactive", exe, "--game-dir", game,
               "--self-test", *args]
        result = subprocess.run(cmd, cwd=root, env=dict(env, **changes), stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True, timeout=100)
        text = result.stdout
        if result.returncode or any(s in text for s in ("Sanitizer", "runtime error:", "Traceback")):
            raise AssertionError(f"{args}: {result.returncode}\n{text[-1800:]}")
        return text

    def drew(log, label):
        assert re.search(rf"ra2: {label}, draws [1-9]", log), log[-950:]

    def steps(text, prefix):
        return [line for line in text.splitlines() if line.startswith(prefix)]

    saved = run("--production", "--language", "zh", RA2_TEST_TRIAL_STORE="write")
    drew(saved, "Hub building OUTPOST, frames 2, shadows 1")
    # Explicit profiles can live outside a read-only game directory.
    profile = root / "自选 图片.Ini"
    profile.write_bytes((game / "TRIALART.INI").read_bytes())
    local_config = game / "TRIALART.INI"
    local_config.write_bytes(b"[BuildingImages]\nHub=Missing\n")
    normal = run("--production", "--art-config", profile.name)
    local_config.write_bytes(profile.read_bytes())
    original = run("--production", "--engine-sidebar", "--language", "zh")
    for trial in (normal, original):
        drew(trial, "Post building BARRACK, frames 2, shadows 1")
        drew(trial, "Post buildup BUILDUP, frames 6, shadows 1")
        drew(trial, "Post cameo")
    drew(original, "Hub cameo")

    # The pack can supply art, but only a separate local TRIALART.INI opts in.
    files = {p.name: p.read_bytes() for p in game.iterdir()}
    for name in files:
        (game/name).unlink()
    # RLE with cropped bounds. Transparent runs must count towards the width.
    row = pack("<H", 56) + bytes((0, 3)) + bytes([7])*50 + bytes((0, 3))
    files["BADGE.SHP"] = pack("<4H4HB11xI",0,60,48,1,2,4,56,32,3,32) + row*32
    # Hub names an ART section directly. Post goes through the local rules;
    # the MD files must win over conflicting classic entries in the same MIX.
    files["RULES.INI"] = b"[Quarters]\r\nImage=Missing\r\n"
    files["ART.INI"] = b"[Station]\r\nImage=Missing\r\n"
    files["RULESMD.INI"] = b"[BuildingTypes]\r\n1=Quarters\r\n[Quarters]\r\nImage=Bunks\r\n"
    files["ARTMD.INI"] = (b"[Station]\r\nImage=OUTPOST\r\nFoundation=2x2\r\n"
                          b"[Bunks]\r\nImage=BARRACK\r\nBuildup=BUILDUP\r\nFoundation=2x2\r\nCameo=badge\r\n")
    (game/"ra2MD.mix").write_bytes(archive({"LOCALMD.MIX": archive(files)}))
    local = game/"TrialArt.ini"
    local.write_bytes(b"[UnitArt]\r\nHub=Station\r\nPost=Quarters\r\n")
    matched = run("--production", "--engine-sidebar")
    drew(matched, "Post building BARRACK, frames 2, shadows 1")
    drew(matched, "Post buildup BUILDUP, frames 6, shadows 1")
    drew(matched, "Hub building OUTPOST, frames 2, shadows 1")
    drew(matched, "Post cameo")

    rec = root/"battle.rec"
    local.write_bytes(b"[UnitArt]\r\nHub=Bunks\r\nPost=Quarters\r\n[BuildingImages]\r\nHub=Station\r\n")
    live = run("--base-battle", "--air-support", "--defenses", "--record-file", rec)
    drew(live, "Hub building OUTPOST, frames 2, shadows 1")
    data = rec.read_bytes()
    assert all(token not in data for token in (str(game).encode(), b"OUTPOST", b"Quarters", b"Bunks"))
    local.unlink()
    restored = run("--production", "--engine-sidebar", RA2_TEST_TRIAL_STORE="read")
    replay = run("--replay-file", rec)
    for log in (restored, replay):
        assert "Hub building " not in log and "Post cameo," not in log
    after = steps(restored,"disk frame ")
    states = steps(live,"step ")
    assert len(after) == 35 and after == steps(saved,"disk frame ")
    assert len(states) >= 300 and states == steps(replay,"step ")
    print(f"Two sidebars, building stages, {len(after)} save and {len(states)} replay frames OK")

    # Climate suffixes win over NewTheater. An empty mask is allowed,
    # but the same placeholder can never stand in for the body.
    (game/"ARTMD.INI").write_bytes(b"[Camp]\r\nImage=GAPOST\r\nBuildup=GAUP\r\n"
                                  b"Foundation=2x2\r\nTheater=yes\r\nNewTheater=yes\r\n")
    (game/"gapost.tem").write_bytes(files["BARRACK.SHP"][:56] + bytes(24) + files["BARRACK.SHP"][80:])
    (game/"GAUP.TEM").write_bytes(files["BUILDUP.SHP"][:152] + bytes(24) + files["BUILDUP.SHP"][176:])
    local.write_bytes(b"[UnitArt]\r\nPost=Camp\r\n")
    seasonal = run("--production", "--engine-sidebar")
    drew(seasonal, "Post building GAPOST, frames 2, shadows 1")
    drew(seasonal, "Post buildup GAUP, frames 6, shadows 1")
    (game/"gapost.tem").write_bytes(files["BARRACK.SHP"][:8] + bytes(24) + files["BARRACK.SHP"][32:])
    missing = run("--production")
    assert "cannot load Post building" in missing and "Post building GAPOST" not in missing
    print("Temperate buildings and construction kept empty shadows and rejected empty bodies")

    # A two-frame sheet with shadows disabled uses both states for damage.
    (game/"two.shp").write_bytes(files["OUTPOST.SHP"][:6] +
                                pack("<H",2) + files["OUTPOST.SHP"][8:])
    (game/"ARTMD.INI").write_bytes(b"[Large]\r\nImage=OUTPOST\r\nFoundation=3x3\r\n"
                                   b"[Backup]\r\nImage=BARRACK\r\nBuildup=BUILDUP\r\nCameo=badge\r\n")
    (game/"cut.shp").write_bytes(files["BUILDUP.SHP"][:-1])
    (game/"bad.shp").write_bytes(files["BADGE.SHP"][:-1])
    # An explicit selection overrides the general one even if it cannot load.
    local.write_bytes(b"[UnitArt]\r\nPost=Backup\r\n"
                      b"[BuildingImages]\r\nHub=two\r\nPost=Large\r\n[BuildingShadows]\r\nHub=no\r\n"
                      b"[BuildingBuildups]\r\nPost=cut\r\n[Cameos]\r\nPost=bad\r\nHub=OUTPOST\r\n")
    fallback = run("--production", "--engine-sidebar")
    drew(fallback, "Hub building two, frames 2, shadows 0")
    assert not re.search(r"ra2: Post (?:building|buildup|cameo).*draws", fallback), fallback[-1000:]
    for label in ("Post building", "Post buildup", "Post cameo", "Hub cameo"):
        assert f"cannot load {label} in TRIALART.INI" in fallback, fallback[-1000:]
    print("Incompatible foundations, truncated buildup, wrong icon size and truncated RLE kept defaults")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="trial art ") as folder:
        check(Path(sys.argv[1]).resolve(strict=True), Path(folder))
