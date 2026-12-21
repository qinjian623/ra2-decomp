#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the original command and production sound paths on SDL's dummy output."""
import os
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from lan_mission_test import multiplayer_fixtures  # noqa: E402
from production_mission_test import production_fixtures  # noqa: E402


def run(exe, factory):
    with TemporaryDirectory(prefix="ra2 trial audio ") as folder:
        root = Path(folder)
        env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_VIDEO_DRIVER="dummy",
                   SDL_RENDER_DRIVER="software", XDG_CONFIG_HOME=str(root / "config"),
                   RA2_CONFIG_READONLY="1")
        if factory:
            production_fixtures(root)
            from trial_score import TRACKS, trial_score
            trial_score(root, exe.parent)
            for name in TRACKS:
                assert (root / name).read_bytes() == (exe.parent / "trial-score" / name).read_bytes()
            mode = "--test-factory-audio"
        else:
            multiplayer_fixtures(root, skirmish=True)
            mode = "--test-scout-audio"
        subprocess.run([exe, mode], env=env, cwd=root, check=True, timeout=60 if factory else 35)
        if not factory:
            # Rules still refer to cue names when SDL cannot open the device.
            env.update(SDL_AUDIO_DRIVER="missing-driver", SDL_AUDIODRIVER="missing-driver")
            subprocess.run([exe, "--test-skirmish"], env=env, cwd=root, check=True, timeout=45)


if __name__ == "__main__":
    executable = Path(sys.argv[1]).resolve(strict=True)
    run(executable, False)
    run(executable, True)
