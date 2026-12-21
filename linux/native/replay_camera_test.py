#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Detach, pan and return to the recorded camera without changing any orders."""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from base_map_test import plateau  # noqa: E402


def compare(recorded, viewed):
    assert len(recorded) == len(viewed) and len(viewed) > 36
    changed = []
    for n, (a, b) in enumerate(zip(recorded, viewed)):
        left, right = a.split(), b.split()
        assert left[3] == right[3] == "view"
        assert left[:4] == right[:4] and left[6:] == right[6:], (a, b)
        if left[4:6] != right[4:6]:
            assert 9 <= n < 12 or 19 <= n < 22, (n, a, b)
            changed.append(n)
    assert all(n in changed for n in range(9, 12)), changed
    print(f"Replay view moved on {changed}, all {len(recorded)} simulation steps match", flush=True)


def check(exe, root):
    script = Path(__file__).resolve().with_name("mission_test.py")
    env = dict(os.environ, HOME=str(root), XDG_CONFIG_HOME=str(root / "cfg"),
               XDG_DATA_HOME=str(root / "data"), RA2_CONFIG_READONLY="1",
               SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    env.pop("RA2_TEST_REPLAY_VIEW", None)
    env.pop("RA2_TEST_REPLAY_EXIT", None)
    board = root / "高原.yrm"
    board.write_bytes(plateau())

    def run(*args, viewer=False):
        result = subprocess.run([sys.executable, script, "--interactive", exe, "--self-test",
                                 "--battlefield", board, *args],
                                cwd=root, env=dict(env, RA2_TEST_REPLAY_VIEW="1") if viewer else env,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=125)
        assert not result.returncode and not any(w in result.stdout for w in ("runtime error:", "Sanitizer")), (
            result.returncode, result.stdout[-1400:])
        return [line for line in result.stdout.splitlines() if line.startswith("step ")]

    for i, flags in enumerate(((), ("--engine-sidebar",))):
        output = root / f"视角 {i}.rec"
        recorded = run("--base-battle", "--shroud", "--language", "zh", "--record-file", output, *flags)
        original = output.read_bytes()
        played = run("--replay-file", output, "--language", "en", viewer=True)
        assert output.read_bytes() == original
        compare(recorded, played)


if __name__ == "__main__":
    with TemporaryDirectory(prefix="Trial camera ") as folder:
        check(Path(sys.argv[1]).resolve(), Path(folder))
