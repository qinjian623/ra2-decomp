#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare uninterrupted infantry movement with a new process loading the same game."""
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory


def main(program: Path) -> None:
    # save_game_test.cpp creates its own map, house and unit. A read-only slot
    # also checks that the second process never replaces its input.
    with TemporaryDirectory(prefix="ra2-arm64-save-") as scratch:
        saved = Path(scratch) / "Roundtrip.sav"
        continuous = subprocess.check_output([program], cwd=scratch, timeout=25)
        original = saved.read_bytes()
        saved.chmod(0o400)
        restored = subprocess.check_output([program, "--load"], cwd=scratch, timeout=25)
        if saved.read_bytes() != original:
            raise AssertionError("Loading changed the saved game")
        frames = continuous.splitlines()
        if not continuous.startswith(b"235 ") or len(frames) < 10:
            raise AssertionError("Missing reference frames after saving at frame 235")
        if continuous != restored:
            for expected, actual in zip(frames, restored.splitlines()):
                if expected != actual:
                    raise AssertionError(f"Movement differs: expected {expected!r}, loaded {actual!r}")
            raise AssertionError("Restored movement trace length differs")
        print(f"Compared {len(frames)} consecutive frames across two processes")


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve(strict=True))
