#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Capture the three neutral sites through normal engineer orders."""
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True


def exercise(exe, home):
    base = Path(__file__).resolve().parent
    command = [sys.executable, base / "mission_test.py", "--interactive", exe]
    env = dict(os.environ, HOME=str(home), XDG_CONFIG_HOME=str(home / "config"),
               XDG_DATA_HOME=str(home / "data"), SDL_VIDEO_DRIVER="dummy",
               SDL_AUDIO_DRIVER="dummy", SDL_RENDER_DRIVER="software", RA2_CONFIG_READONLY="0")
    for key in ("RA2_TEST_TRIAL_STORE", "RA2_TEST_SLOT", "RA2_TEST_REPLAY_EXIT", "RA2_TEST_RELIEF"):
        env.pop(key, None)

    def run(*args, expected=0, **opts):
        p = subprocess.run([*command, *args], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           cwd=home, env=dict(env, **opts), timeout=110, text=True, errors="replace")
        log = p.stdout
        if p.returncode != expected or any(w in log for w in ("Sanitizer", "runtime error:", "Traceback")):
            raise AssertionError((args, p.returncode, log[:600], log[-1200:]))
        return log

    sample = (base.parent / "examples/relief.map").read_text(encoding="utf-8")
    target = home / "收入站.map"
    for old, new, message in (
            ("Engineers=yes", "Engineers=no", "requires Technology/Engineers"),
            ("Sites=yes", "Sites=no", "requires Technology/Sites=yes"),
            ("Neutral,Clinic", "Away,Clinic", "must start as Neutral"),
            ("256,20,20", "256,22,16", "overlaps"),
            ("256,20,20", "256,22,22", "on ore"),
            ("256,20,20", "256,27,29", "Structures/3"),
            ("Engineers=yes", "Engineers=yes\nNavy=yes", "needs land")):
        changed = sample.replace(old, new)
        if new.endswith("Navy=yes"):
            changed = changed.replace("256,20,20", "256,19,15")
        assert changed != sample
        target.write_text(changed, encoding="utf-8")
        log = run("--self-test", "--scenario", target, expected=2)
        assert message in log, (new, log[-450:])

    # Put all optional building types in the same rules file. Test both a
    # valid foundation and a shore with just the last column under water.
    from trial_terrain_test import make_map, theater
    theater(home, art=True)
    (home / "river.yrm").write_bytes(make_map("open"))
    target = home / "中立设施.map"
    run("--export-scenario", target.name, "--battlefield", "river.yrm", "--starts", "1")
    script = target.read_text(encoding="utf-8")
    buildings = sample.split("[Structures]\n", 1)[1].split("\n[Infantry]", 1)[0].splitlines()[1:]
    positions = ("48,45", "49,50", "51,47")
    sites = []
    for line, pos in zip(buildings, positions):
        fields = line.split(",")
        fields[3:5] = pos.split(",")
        sites.append(",".join(fields))
    script = script.replace("[Houses]", "\n".join(sites) + "\n[Houses]")
    script += "\n[Technology]\nEngineers=yes\nSites=yes\nAircraft=yes\nNavy=yes\nDefenses=yes\nShields=yes\n"
    target.write_text(script, encoding="utf-8")
    external = ("--self-test", "--scenario", target.name)
    log = run(*external)
    assert "scenario MISSION COMPLETE" in log and "4 structures" in log, log[:1000]
    for pos, error in (("54,47", "needs land"), ("49,49", "overlaps"), ("44,50", "on ore")):
        target.write_text(script.replace("256,51,47", f"256,{pos}"), encoding="utf-8")
        log = run(*external, expected=2)
        assert error in log, (pos, log[-400:])

    # The example ID must be sufficient to find its map, even for playback
    # or a save loaded from a directory with a different local file.
    (home / "relief.map").write_text("not this map", encoding="utf-8")
    play = ("--self-test", "--example", "relief")
    output = home / "收入与修复.rec"
    log = run(*play, "--language", "zh", "--record-file", output, RA2_TEST_RELIEF="1")
    assert "scenario MISSION COMPLETE" in log, log[-900:]
    original = output.read_bytes()
    replay = run("--self-test", "--language", "en", "--replay-file", output)
    assert output.read_bytes() == original and "playback finished" in replay, replay[-900:]
    steps = [line for line in log.splitlines() if line.startswith("step ")]
    assert len(steps) > 166 and steps == [line for line in replay.splitlines() if line.startswith("step ")]
    # Compare owner, income and healing on the very first tick of each
    # change. The passive owner receives no money before the first capture.
    history = []
    for row in steps:
        cash = list(map(int, re.findall(r" cash (\d+)", row)))
        assert cash[2:] == [0, 0], row
        infantry = int(re.search(r" 15\.0\.3968\.4992\.0\.(\d+)\.", row)[1])
        vehicle = int(re.search(r" 1\.0\.4992\.3968\.0\.(\d+)\.", row)[1])
        history.append((row.count(" 6.0.") - 1, cash[0], infantry, vehicle))
    assert history[0] == (0, 15000, 25, 37) and history[-1] == (3, 15520, 49, 49)
    changes = []
    for tick, (prev, state) in enumerate(zip(history, history[1:]), 2):
        held, credits, soldier, vehicle = state
        if credits != prev[1]:
            changes.append((tick, credits - prev[1]))
        assert soldier == prev[2] + (4 if held >= 2 and (tick - 1) % 15 == 0 else 0), state
        assert vehicle == prev[3] + (6 if held == 3 and (tick - 1) % 15 == 0 else 0), state
    assert changes == [(59, 400), (103, 60), (147, 60)], changes

    def disk(op, language):
        trace = run(*play, "--language", language, RA2_TEST_RELIEF="1", RA2_TEST_TRIAL_STORE=op)
        assert f"disk test {op} OK" in trace, trace[-700:]
        return [line for line in trace.splitlines() if line.startswith("disk frame ")]

    saved = disk("write", "zh")
    restored = disk("read", "en")
    assert len(saved) == 35 and saved == restored, (saved[:1], restored[:1])
    assert " relief 37 0 " in saved[0] and " relief 45 6 " in saved[-1]
    assert " credits 15460 " in saved[0] and " credits 15520 " in saved[-1]
    identifier, = (home / "data/ra2-decomp/trials").glob("*.zip")
    chosen = run("--self-test", "--load-save", identifier.stem)
    assert "resumed save at frame 140" in chosen, chosen[-500:]
    print(f"ra2: relief income, healing, {len(steps)} replay ticks and {len(saved)} restored frames OK")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 facilities ") as home:
        exercise(Path(sys.argv[1]).resolve(strict=True), Path(home))
