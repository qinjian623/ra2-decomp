#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the complete trial art directory with the Linux game."""
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from sample_art import write  # noqa: E402


def check(exe, root):
    game = root/"自制 图片"
    write(game)
    snapshot = {f.name: f.read_bytes() for f in game.iterdir()}
    try:
        write(game)
    except FileExistsError:
        pass
    else:
        raise AssertionError("generator accepted a non-empty folder")
    env = {k: v for k, v in os.environ.items() if not k.startswith("RA2_TEST_")}
    env.update(HOME=str(root), XDG_CONFIG_HOME=str(root/"config"), XDG_DATA_HOME=str(root/"data"),
               RA2_CONFIG_READONLY="1", SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
               SDL_AUDIO_DRIVER="dummy")

    def run(*args):
        p = subprocess.run([exe, "--game-dir", game, *args], cwd=root, env=env, timeout=155,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if p.returncode or any(s in p.stdout for s in ("Sanitizer", "runtime error:", "Traceback")):
            raise AssertionError(f"{args}: {p.returncode}\n{p.stdout[-1800:]}")
        return p.stdout

    inventory = run("--list-unit-art")
    assert "Local unit art (19)" in inventory, inventory
    for kind, count in (("Building", 11), ("Infantry", 2), ("Vehicle", 5), ("Aircraft", 1)):
        assert len(re.findall("^"+kind+" ", inventory, re.M)) == count, inventory
    assert inventory.count(" cameo=") == 16 and inventory.count(" stages=6") == 8, inventory
    assert inventory.count(" turret=") == inventory.count(" barrel=") == 2, inventory
    assert inventory.count(" shadows=yes") == 13, inventory
    expected = dict(line.split("=", 1) for line in snapshot["TRIALART.INI"].decode().splitlines() if "=" in line)
    assert len(expected) == 19
    drawn = {}
    for args in (("--example", "harbour"), ("--example", "relief"),
                 ("--base-battle", "--starting-units", "5", "--defenses")):
        log = run("--mission-test", "--self-test", *args)
        for role, stem in re.findall(r"ra2: (\w+) (?:model|building|infantry) (\w+),.*draws [1-9]", log):
            assert expected[role] == stem, (role, stem)
            drawn[role] = stem
    assert drawn == expected, sorted(expected.keys() - drawn.keys())
    assert snapshot == {f.name: f.read_bytes() for f in game.iterdir()}, "game directory was modified"
    print("All 19 trial roles drawn, 16 production icons and 8 construction animations indexed")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2-sample-art-") as tmp:
        check(Path(sys.argv[1]).resolve(), Path(tmp))
