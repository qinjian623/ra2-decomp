#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the engine setup dialog, the resulting battle, saves and replays."""
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


def command(exe, root):
    env = dict(os.environ, HOME=str(root), XDG_DATA_HOME=str(root / "data"),
               XDG_CONFIG_HOME=str(root / "config"), SDL_VIDEO_DRIVER="dummy",
               SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy", RA2_CONFIG_READONLY="1")
    for key in ("RA2_TEST_SKIRMISH_EXTRA", "RA2_TEST_SKIRMISH_TOGGLE", "RA2_TEST_SHIELD_AI",
                "RA2_TEST_RANDOM_PICKER", "RA2_TEST_TRIAL_STORE", "RA2_TEST_REPLAY_EXIT", "RA2_TEST_SLOT"):
        env.pop(key, None)

    def run(*args, error="", **options):
        result = subprocess.run([exe, "--mission-test", *args], cwd=root, env=dict(env, **options),
                                capture_output=True, text=True, timeout=175)
        log = result.stdout + result.stderr
        if (result.returncode != (2 if error else 0) or error not in log or
                any(term in log for term in ("Sanitizer", "runtime error:", "Traceback"))):
            raise AssertionError(f"{args} returned {result.returncode}\n{log[-1400:]}")
        return result.stdout

    return run


def exercise(exe, root):
    run = command(exe, root)
    battle = ("--engine-skirmish", "--self-test", "--players", "2", "--language", "zh")
    # A preselected shield can still be turned off by clicking its label.
    active = "computer building shields active"
    game = run(*battle, "--shields", RA2_TEST_SKIRMISH_TOGGLE="1")
    assert active not in game
    assert "skirmish field 2, credits 7300, speed 6, 2 players" in game
    assert "skirmish opening speed 6" in game and "starting teams 1 2" in game
    assert "starting AI seat 2, level 0" in game and "opponent credits 14600" in game
    assert "TRIAL WON" in game and "attack, win and restart OK" in game
    assert not run("--list-saves")
    saved = run(*battle, "--shields", RA2_TEST_TRIAL_STORE="write", RA2_CONFIG_READONLY="0")
    assert "disk test write OK" in saved
    row, = run("--list-saves").splitlines()
    _, mode, slot, source, identifier = row.split("\t")
    assert (mode, slot, source) == ("base", "/F6", "-")
    resumed = run("--load-save", identifier, "--self-test", "--language", "en")
    assert active in saved and active in resumed
    for log in (game, resumed):
        assert "restored skirmish seat 1, country 0, color 0, start 1" in log
        assert "restored skirmish seat 2, country 1, color 1, start 0" in log
        assert "restored teams 1 2" in log
    assert "resumed save at frame 35, paused 1" in resumed

    # A larger map with a vacant middle row, a random start and allies.
    recording = root / "三人 对局.rpl"
    before = run("--engine-skirmish", "--self-test", "--resolution", "1024x768", "--engine-sidebar",
                 "--shields", "--record-file", recording, RA2_TEST_SKIRMISH_EXTRA="1")
    assert "skirmish keyboard, IME, vacant rows, sliders and buttons OK" in before
    assert "starting skirmish seat 1, country 1, color 5, start 7" in before
    assert "starting teams 1 1 4" in before and "starting AI seat 3, level 1" in before
    after = run("--self-test", "--replay-file", recording, "--language", "zh")
    steps = [line for line in before.splitlines() if line.startswith("step ")]
    assert len(steps) == 510 and steps == [line for line in after.splitlines() if line.startswith("step ")]
    magic, header, body = recording.read_bytes().split(b"\n", 2)
    meta = json.loads(header)
    assert meta["shield_ai"] is True and meta["shields"] is True and active in before and active in after
    settings = meta["formation"]
    assert settings["speed"] == meta["game_speed"] == 6 and settings["field"] == 1
    assert settings["limit"] == 8 and len(settings["seats"]) == 3
    assert settings["seats"][2][2] == -2 and "桥𠀀北" not in json.dumps(meta, ensure_ascii=False)

    bad = root / "bad.rpl"
    # Older recordings with shields have no computer defense flag. Keep
    # their old behavior, even if the parent process sets an environment flag.
    legacy = dict(meta)
    del legacy["shield_ai"]
    bad.write_bytes(b"\n".join((magic, json.dumps(legacy).encode(), body)))
    old = run("--self-test", "--replay-file", bad, RA2_TRIAL_SHIELD_AI="1")
    assert active not in old and steps == [line for line in old.splitlines() if line.startswith("step ")]
    for invalid in (dict(meta, shield_ai=1), {k: v for k, v in meta.items() if k != "shields"}):
        bad.write_bytes(b"\n".join((magic, json.dumps(invalid).encode(), body)))
        run("--self-test", "--replay-file", bad, error="invalid replay settings")
    for key, value in (("field", 2), ("limit", 2), ("speed", True), ("seats", [[1, 0, 7]] * 3)):
        invalid = dict(meta, formation=dict(settings, **{key: value}))
        bad.write_bytes(b"\n".join((magic, json.dumps(invalid).encode(), body)))
        run("--self-test", "--replay-file", bad, error="invalid skirmish")
    for extra in (("--credits", "5000"), ("--side", "blue"), ("--resume",), ("--replay-file", recording)):
        run(*battle, *extra, error="--engine-skirmish uses the dialog")
    print("Engine skirmish: map, credits, teams, starts, win, save and 510 replay frames OK")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2-skirmish-") as folder:
        exercise(Path(sys.argv[1]).resolve(), Path(folder))
