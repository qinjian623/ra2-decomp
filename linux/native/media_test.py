#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check startup without an installation, then cancel an actual media dialog."""
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from mission_test import fixtures  # noqa: E402


def run(root, program, option, code, expected):
    before = {p.name: p.read_bytes() for p in root.iterdir() if p.is_file()}
    process = subprocess.run([program, option], cwd=root, capture_output=True, timeout=15)
    if process.returncode == 77:
        sys.exit(77)
    log = process.stdout + process.stderr
    if (process.returncode != code or expected not in log or b"Sanitizer" in log or
            b"runtime error:" in log):
        raise AssertionError((option, process.returncode, log[-1600:]))
    assert before == {p.name: p.read_bytes() for p in root.iterdir() if p.is_file()}


if __name__ == "__main__":
    game, test = (Path(p).resolve() for p in sys.argv[1:])
    with TemporaryDirectory() as temp:
        directory = Path(temp)
        run(directory, game, "--check-startup", 4, b"RA2MD.CSF")
        (directory / "RA2MD.CSF").write_bytes(b"CSF")
        run(directory, game, "--check-startup", 4, b"truncated CSF")
        (directory / "RA2MD.CSF").unlink()
        fixtures(directory)
        for action in ("cancel", "escape"):
            run(directory, test, "--test-startup-" + action, 0, b"game disc check cancelled")
