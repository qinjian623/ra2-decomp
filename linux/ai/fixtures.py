# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate the two-seat ground exercise in the worker's private directory."""
from pathlib import Path
import sys


def main():
    # Test fixtures add their own paths to sys.path. Keep that in this subprocess.
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "native"))
    from base_mission_test import base_fixtures, configure_opponents
    from trial_visibility import visibility

    root = Path.cwd()
    if any(root.iterdir()):
        raise ValueError("Expected an empty directory for the generated exercise")
    credits, difficulty, count = sys.argv[1:]
    base_fixtures(root, 2)
    configure_opponents(root, int(credits), difficulty, starting_units=int(count))
    visibility(root, True)


if __name__ == "__main__":
    main()
