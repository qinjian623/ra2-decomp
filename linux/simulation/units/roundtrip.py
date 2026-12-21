#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Resume a moving vehicle, active fire, and the last shots after a loss."""
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory


def trace(program, action, checkpoint, directory):
    result = subprocess.run(
        [program, action, str(checkpoint)], cwd=directory,
        capture_output=True, text=True, timeout=10,
    )
    if result.returncode:
        raise RuntimeError(f"{action} at {checkpoint} failed\n{result.stderr}")
    return result.stdout.splitlines()


def main(program):
    for checkpoint in (27, 101, 153):
        with TemporaryDirectory(prefix="ra2-encounter-") as directory:
            before = trace(program, "--save", checkpoint, directory)
            saved = Path(directory) / "Encounter.sav"
            saved.chmod(0o400)
            after = trace(program, "--load", checkpoint, directory)
            if not before or len(before) != len(after):
                raise AssertionError(f"checkpoint {checkpoint} produced different frame counts")
            for frame, (original, restored) in enumerate(zip(before, after), checkpoint):
                if restored != original or not original.startswith(f"{frame} "):
                    raise AssertionError(
                        f"checkpoint {checkpoint} differs on frame {frame}\n{original}\n{restored}"
                    )
            print(f"{len(after)} frames matched from checkpoint {checkpoint}")


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve(strict=True))
