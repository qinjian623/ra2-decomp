#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the engine skirmish dialog on user maps and a selected ZIP entry."""
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile

sys.dont_write_bytecode = True
from base_map_test import eight_starts, four_corners, plateau  # noqa: E402
from engine_skirmish_test import command  # noqa: E402


def exercise(exe, root):
    run = command(exe, root)
    game = root / "本地 地图"
    game.mkdir()
    common = ("--self-test", "--game-dir", game)
    start = (*common, "--engine-skirmish", "--language", "zh", "--battlefield")
    # An unused point must not reduce the list to two equal coordinates.
    partial = game / "不连续.map"
    partial.write_bytes(four_corners().replace(b"Waypoint2=80,80", b"Waypoint2=44,44")
                        .replace(b"1=80080", b"1=44044"))
    result = run(*start, partial.name, "--players", "2")
    assert "starts (44, 44), (44, 80), yards" in result
    assert "skirmish field 1, credits 7300, speed 6, 2 players" in result
    assert "starting skirmish seat 1, country 0, color 0, start 1" in result
    assert "mining and AI attack OK" in result
    partial.write_bytes(plateau().replace(b"Waypoint2=80,80", b"Waypoint2=44,44")
                        .replace(b"1=80080", b"1=44044"))
    run(*start, partial.name, error="at least two different playable starts")
    run(*start, partial.name, "--starts", "2", "1", error="--engine-skirmish uses the dialog")

    archive = game / "战场 8.zip"
    data = eight_starts()
    with ZipFile(archive, "w", compression=ZIP_DEFLATED) as pack:
        pack.writestr("OTHER.MAP", plateau())
        pack.writestr("HILLS.YRM", data)
    name = archive.name + ":HILLS.YRM"
    recording = root / "三人 录像.rpl"
    before = run(*start, name, "--engine-sidebar", "--resolution", "1024x768",
                 "--record-file", recording, RA2_TEST_SKIRMISH_EXTRA="1")
    assert "starting skirmish seat 1, country 1, color 5, start 7" in before
    assert "starting teams 1 1 4" in before
    replay = (*common, "--battlefield", name, "--replay-file")
    after = run(*replay, recording)
    steps = [s for s in before.splitlines() if s.startswith("step ")]
    assert len(steps) == 510 and steps == [s for s in after.splitlines() if s.startswith("step ")]
    magic, header, body = recording.read_bytes().split(b"\n", 2)
    meta = json.loads(header)
    setup = meta["formation"]
    assert setup["field"] == 0 and setup["limit"] == 8 and len(setup["seats"]) == 3
    assert meta["starts"] == list(range(1, 9)) and setup["seats"][2][2] == -2
    assert str(game).encode() not in header
    bad = root / "bad.rpl"
    for invalid, error in ((dict(meta, starts=meta["starts"][:3]), "invalid replay starting positions"),
                           (dict(meta, formation=dict(setup, field=1)), "invalid skirmish settings")):
        bad.write_bytes(b"\n".join((magic, json.dumps(invalid).encode(), body)))
        run(*replay, bad, error=error)
    run(*common, "--replay-file", recording, error="replay requires the original --battlefield")

    saved = run(*start, name, RA2_TEST_SKIRMISH_EXTRA="1", RA2_TEST_TRIAL_STORE="write", RA2_CONFIG_READONLY="0")
    assert "disk test write OK" in saved
    row, = run("--list-saves").splitlines()
    _, mode, slot, source, identifier = row.split("\t")
    assert (mode, slot, source) == ("base", "/F6", name)
    resume = (*common, "--load-save", identifier)
    resumed = run(*resume)
    assert "resumed save at frame 35, paused 1" in resumed
    assert "restored skirmish seat 1, country 1, color 5, start 7" in resumed
    assert "restored teams 1 1 4" in resumed
    # A map with the same number of starts but different playable bounds.
    changed = game / "changed.map"
    changed.write_bytes(data.replace(b"LocalSize=2,2,60,56", b"LocalSize=3,3,58,54"))
    run(*resume, "--battlefield", changed.name, error="save requires the original map")
    print("Engine setup: duplicate starts, ZIP, eight sites, three players, F6 and 510 replay frames OK")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2-setup-") as folder:
        exercise(Path(sys.argv[1]).resolve(), Path(folder))
