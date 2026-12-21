#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate maps from the original map picker and continue the match."""
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from engine_skirmish_test import command  # noqa: E402


def exercise(exe, root):
    game = root / "本地 游戏"
    game.mkdir()
    run = command(exe, root)
    common = ("--self-test", "--game-dir", game)
    start = (*common, "--engine-skirmish", "--shields")
    maps = root / "data" / "ra2-decomp" / "maps"
    islands = maps / "Field-8P-122-Islands.map"
    land = maps / "Field-4P-124-Medium-Ore60.map"

    # The picker backs out of a bad seed, returns to the original selection
    # and tries again. A read-only folder must not lose the current setup.
    rejected = run(*start, "--players", "2", RA2_TEST_RANDOM_PICKER="readonly")
    assert "restored draft for 2 slots" in rejected and not islands.exists()
    assert "skirmish field 1, credits 7300, speed 4, 2 players" in rejected

    # Keep the row-8 computer and other choices through the first switch.
    # On the smaller map, confirm the row removal and reset only start 8.
    recording = root / "新地图.rpl"
    opts = dict(RA2_TEST_RANDOM_PICKER="shrink", RA2_CONFIG_READONLY="0")
    before = run(*start, "--language", "zh", "--record-file", recording, **opts)
    assert "restored draft for 8 slots" in before and "restored draft for 4 slots" in before
    assert "warned before removing the last computer" in before
    assert "8 separate starting islands" in before and not list(game.iterdir())
    assert islands.is_file() and land.is_file()
    magic, header, body = recording.read_bytes().split(b"\n", 2)
    assert str(root).encode() not in header and b"Field-" not in header and "桥𠀀北".encode() not in header
    meta = json.loads(header)
    assert meta["kind"] == "base" and meta["shields"] and meta["teams"] == [1, 2]
    assert meta["formation"]["seats"] == [[1, 5, -2], [1, 1, 0]] and meta["starts"] == [1, 2, 3, 4]
    assert meta["generated_map"] == [4, 124, 0, 1, 60]
    replay = (*common, "--replay-file", recording)
    after = run(*replay)
    steps = [s for s in before.splitlines() if s.startswith("step ")]
    assert len(steps) == 510 and steps == [s for s in after.splitlines() if s.startswith("step ")]

    # Neither --game-dir nor links may silently replace the personal map.
    moved = land.rename(game / land.name)
    run(*replay, error="original --battlefield")
    land.symlink_to(moved)
    run(*replay, error="original --battlefield")
    manual = run(*replay, "--battlefield", moved)
    assert steps == [s for s in manual.splitlines() if s.startswith("step ")]
    land.unlink()
    moved.rename(land)
    other = maps.rename(maps.with_name("other"))
    maps.symlink_to(other, target_is_directory=True)
    run(*replay, error="original --battlefield")
    maps.unlink()
    other.rename(maps)

    edited = root / "edited.rpl"

    def reject(settings, message):
        edited.write_bytes(b"\n".join((magic, json.dumps(settings).encode(), body)))
        run(*common, "--replay-file", edited, error=message)

    # A legacy replay still needs its map, and automatic selection still
    # checks all the converted battlefield data before starting playback.
    reject({k: v for k, v in meta.items() if k != "generated_map"}, "original --battlefield")
    setup = dict(meta["setup"])
    setup["mission.map"] ^= 1
    reject(dict(meta, setup=setup), "same battlefield and trial rules")
    for values in (land.name, [4, 124, 0, 1], [4, 124, False, 1, 60], [4, 124.0, 0, 1, 60],
                   [3, 124, 0, 1, 60], [4, 65536, 0, 1, 60], [4, 124, -1, 1, 60],
                   [4, 124, 0, 4, 60], [4, 124, 0, 1, 101]):
        reject(dict(meta, generated_map=values), "invalid generated map settings")

    # Reuse the existing files, with the installation elsewhere. Loading the
    # save should look for its map in the personal map directory.
    times = [p.stat().st_mtime_ns for p in (islands, land)]
    saved = run(*start, RA2_TEST_TRIAL_STORE="write", **opts)
    assert "disk test write OK" in saved and [p.stat().st_mtime_ns for p in (islands, land)] == times
    row, = run("--list-saves").splitlines()
    _, mode, slot, source, identifier = row.split("\t")
    assert (mode, slot, source) == ("base", "/F6", land.name)
    resumed = run(*common, "--load-save", identifier)
    assert "resumed save at frame 35, paused 1" in resumed and "restored teams 1 2" in resumed
    print("Random maps: cancel, read only, 8 to 4 slots, restored settings, F6 and 510 replay frames OK")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2-random-setup-") as folder:
        exercise(Path(sys.argv[1]).resolve(), Path(folder))
