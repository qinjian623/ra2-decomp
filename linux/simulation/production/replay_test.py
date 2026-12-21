#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare saved and resumed games in separate processes, including later frames."""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


def check(program, root):
    directory = root / "game files"
    directory.mkdir()
    config = root / "user profile"
    profile = config / "ra2-decomp" / "registry"

    def run(action, mode):
        env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy",
                   SDL_RENDER_DRIVER="software", XDG_CONFIG_HOME=str(config),
                   RA2_CONFIG_READONLY="0" if action in ("write", "resume") else "1")
        p = subprocess.run([program, action, mode], cwd=directory, env=env,
                           capture_output=True, timeout=20)
        if p.returncode or b"Sanitizer" in p.stderr:
            raise AssertionError(f"{action} {mode} failed ({p.returncode})\n{p.stderr.decode()}")
        return p.stdout

    before = run("control", "production")
    assert run("missing", "production") == before and not profile.exists()
    reference = {mode: run("write", mode) for mode in ("production", "skirmish")}
    initial = profile.read_bytes()

    def compare(mode, expected):
        original = profile.read_bytes()
        actual = run("read", mode)
        assert expected == actual, f"{mode} changed during replay"
        assert profile.read_bytes() == original
        assert not list(directory.iterdir())
        frames = sum(row.startswith(b"F ") for row in expected.splitlines())
        assert frames >= 100 and (mode=="skirmish" or frames==1201)
        assert b"\nG " in actual, "missing command group"
        print(f"{mode} restored, {frames} identical frames")

    for mode, expected in reference.items():
        compare(mode, expected)
    assert run("cancel", "production") == before
    assert initial == profile.read_bytes()
    # An unknown version is rejected before opening a new game. A different
    # result after replay restores the previous game as well.
    for old, new in [(b"RA2-ORDERS-1 Production", b"RA2-ORDERS-2 Production"),
                     (b"RA2-ORDERS-1 Production", b"RA2-ORDERS-1 BadProfile"),
                     (b"\nA ", b"\nX ")]:
        modified = initial.replace(old, new)
        assert len(initial) == len(modified) and modified != initial
        profile.write_bytes(modified)
        assert run("incompatible", "production") == before
        assert profile.read_bytes() == modified
    profile.write_bytes(initial)
    compare("production", run("resume", "production"))
    compare("economy", run("write", "economy"))
    compare("skirmish", reference["skirmish"])


if __name__ == "__main__":
    with TemporaryDirectory() as folder:
        check(Path(sys.argv[1]).resolve(), Path(folder))
