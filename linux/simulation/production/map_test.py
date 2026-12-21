#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run both base modes on synthetic maps and compare saves in fresh processes."""
from base64 import b64encode
import os
from pathlib import Path
from struct import pack
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "native"))
from landscape_test import archive, block, make_data, terrain


def check(logic, program, root):
    game = root / "maps"
    game.mkdir()
    profile = root / "settings"
    meta, _, grid, _, _ = terrain()
    (game / "Sample.yrm").write_bytes(meta + grid)
    (game / "Copy.YRO").write_bytes(archive({
        "Copy.pkt": b"[MultiMaps]\r\n1=Sample\r\n", "Sample.map": meta + grid,
    }))
    (game / "Other.yrm").write_bytes(meta.replace(b"0=18013", b"0=18015") + grid)
    (game / "One.yrm").write_bytes(meta.replace(b"NumberStartingPoints=2", b"NumberStartingPoints=1") + grid)
    large = (b"[Map]\r\nSize=0,0,85,91\r\nLocalSize=2,2,81,83\r\nTheater=TEMPERATE\r\n"
             b"[Waypoints]\r\n0=85035\r\n1=33092\r\n[IsoMapPack5]\r\n1=")
    record = pack("<HHIBBB", 35, 85, 1, 0, 5, 0)
    (game / "Large.yrm").write_bytes(large + b64encode(block(record + bytes(4))) + b"\r\n")

    def run(exe, *args, write=False, cwd=game):
        env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy",
                   SDL_RENDER_DRIVER="software", XDG_CONFIG_HOME=str(profile),
                   RA2_CONFIG_READONLY="0" if write else "1")
        p = subprocess.run([exe, *args], cwd=cwd, env=env, capture_output=True, text=True, timeout=25)
        if p.returncode or "Sanitizer" in p.stderr:
            raise AssertionError(f"{args} returned {p.returncode}\n{p.stdout}\n{p.stderr}")
        return p.stdout

    # Going from the menu's vehicle battle into production replaces the
    # original A* visit arrays. An uninitialized tag used to strand the miner
    # on its first trip when the working directory was 52 bytes long.
    restart = root / ("restart".ljust(max(7, 51 - len(os.fsencode(root))), "_"))
    restart.mkdir()
    output = run(program, "--self-test", "--menu", cwd=restart)
    assert "mining and sale" in output, output

    original = {p.name: p.read_bytes() for p in game.iterdir()}
    saved = run(logic, "Sample.yrm", "write", write=True)
    assert saved.count("frame 332") == 2
    other = run(logic, "Other.yrm", "write", write=True)
    assert other != saved
    registry = profile / "ra2-decomp" / "registry"
    contents = registry.read_bytes()
    assert run(logic, "Copy.YRO", "read") == saved
    assert run(logic, "Other.yrm", "read") == other
    run(logic, "Sample.yrm", "terrain")
    run(logic, "Large.yrm", "production")
    assert registry.read_bytes() == contents
    assert original == {p.name: p.read_bytes() for p in game.iterdir()}

    def window(mode, name, tiles=False):
        output = run(program, "--game-dir", game, "--self-test", "--" + mode, name)
        assert f"{mode} map " in output and "pan, select, train, F5/F9, follow OK" in output, output
        assert (" 0 TMP tiles" not in output) == tiles, output

    window("production", "One.yrm")
    window("skirmish", "Large.yrm")
    make_data(game)
    for mode in ("production", "skirmish"):
        window(mode, "Copy.YRO", tiles=True)
    assert registry.read_bytes() == contents


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 base maps ") as directory:
        check(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), Path(directory))
