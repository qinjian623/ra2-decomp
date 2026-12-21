#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Power loss and recovery, construction controls and cross-language playback."""
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory


def check(exe, root):
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
               RA2_CONFIG_READONLY="1", XDG_DATA_HOME=str(root / "data"), XDG_CONFIG_HOME=str(root / "config"))
    for key in ("RA2_TEST_TRIAL_STORE", "RA2_TEST_SLOT", "RA2_TEST_REPLAY_EXIT",
                "RA2_TEST_SENTRY", "RA2_TEST_RESTORE_POWER"):
        env.pop(key, None)

    def run(*args, contains=None, **options):
        result = subprocess.run([exe, "--mission-test", "--self-test", *args], cwd=root,
                                env=dict(env, **options), text=True, errors="replace", timeout=125,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        log = result.stdout
        if (result.returncode or (contains and contains not in log) or "Sanitizer" in log
                or "runtime error:" in log or "Traceback" in log):
            raise AssertionError((args, result.returncode, log[:500], log[-1100:]))
        return [line for line in log.splitlines() if line.startswith("step ")]

    def compare(name, args, *, scenario=(), **options):
        path = root / (name + ".rec")
        before = run(*scenario, *args, "--record-file", path, "--language", "zh", **options)
        after = run(*scenario, "--replay-file", path, "--language", "en", contains="playback finished")
        assert before and before == after, (name, len(before), len(after))
        print(f"{name}: {len(before)} identical steps")
        return before

    for label, extra in (("侧栏", ()), ("原侧栏", ("--engine-sidebar", "--shields", "--engineers"))):
        build = ("--production", "--defenses", *extra)
        run(*build, contains="separate queues, hold, cancel, load and placement OK", RA2_TEST_SENTRY="1")
        compare(label, build, RA2_TEST_SENTRY="1")

    sample = Path(__file__).resolve().parents[1] / "examples" / "sentry.map"
    source = ("--scenario", sample)
    enemy = re.compile(r" 1\.1\.\d+\.\d+\.0\.(\d+)\.")
    # same mission, without sending the engineer to the neutral power plant
    off = run(*source, "--record-file", root / "停电.rec")
    assert len(off) == 300 and all(enemy.search(row).group(1) == "120" for row in off)
    # The bundled mission is looked up by ID even in a different directory.
    # Replaying should need no --scenario or --game-dir argument.
    (root / "sentry.map").write_text("not the example", encoding="ascii")
    on = compare("恢复供电", ("--example", "sentry"), contains="scenario MISSION COMPLETE",
                 RA2_TEST_RESTORE_POWER="1")
    # The engine logs RTTI and house first. Only one of the two buildings
    # belongs to the player before capture. Damage must follow that change.
    captured = next(i for i, row in enumerate(on) if row.count(" 6.0.") == 2)
    hit = next(i for i, row in enumerate(on) if (m := enemy.search(row)) and int(m.group(1)) < 120)
    assert 0 < captured < hit and not enemy.search(on[-1]), (captured, hit, on[-1])
    print(f"300 frames without damage, power restored at {captured+1}, first hit at {hit+1}")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2-defense-") as directory:
        check(Path(sys.argv[1]).resolve(), Path(directory))
