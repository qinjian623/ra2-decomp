#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Copy only installation media from a player's Steam folder into a local Mac app."""
import argparse
import hashlib
from pathlib import Path
import re
import shutil
import tempfile

# Keep this list consistent with linux/files/installed_release.cpp. The engine
# reads GAMEMD.EXE as data to identify the release, never as executable code.
STEAM_SHA256 = "3e81a61775d2745d1dabe397325ef663cd994ffc194da4e998e3bf5d2d308600"
REQUIRED = frozenset("""
gamemd.exe ra2.mix ra2md.mix language.mix langmd.mix multimd.mix
mapsmd03.mix movmd03.mix thememd.mix
""".split())
ALLOWED = REQUIRED | {
    "expandmd01.mix", "maps01.mix", "maps02.mix", "movies01.mix",
    "movies02.mix", "multi.mix", "theme.mix", "wdt.mix",
}


def collect(source):
    """Never sweep saves, preferences, other executables or linked files into the app."""
    result = {}

    def add(path):
        name = path.relative_to(source).as_posix()
        if path.is_symlink() or not path.is_file() or path.stat().st_size == 0:
            raise ValueError(f"Expected a nonempty installation file: {name}")
        if name.casefold() in result:
            raise ValueError(f"Duplicate file (ignoring case): {name}")
        result[name.casefold()] = path

    for path in sorted(source.iterdir()):
        name = path.name.casefold()
        if name in ALLOWED or re.fullmatch(r"[a-z0-9_-]+\.(mmx|yro)", name):
            add(path)
        elif name == "taunts":
            if path.is_symlink() or not path.is_dir():
                raise ValueError("Taunts must be a real directory")
            for sample in sorted(path.iterdir()):
                if re.fullmatch(r"tau[a-z0-9]+\.wav", sample.name.casefold()):
                    add(sample)
    missing = REQUIRED - result.keys()
    if missing:
        raise ValueError("Incomplete installation, missing " + ", ".join(sorted(missing)))
    # A different edition can open the menu but request a disc in a mission.
    # Check this on the packaging host, even when it cannot run the target app.
    with result["gamemd.exe"].open("rb") as file:
        digest = hashlib.sha256()
        for chunk in iter(lambda: file.read(1024 * 1024), b""):
            digest.update(chunk)
    if digest.hexdigest() != STEAM_SHA256:
        raise ValueError("GAMEMD.EXE does not match Steam 1.001")
    return result


def bundle(source, dest):
    if dest.exists() or dest.is_symlink():
        raise ValueError(f"Refusing to replace existing data: {dest}")
    files = collect(source)
    with tempfile.TemporaryDirectory(dir=dest.parent) as scratch:
        stage = Path(scratch) / "GameData"
        stage.mkdir()
        for path in files.values():
            target = stage / path.relative_to(source)
            target.parent.mkdir(exist_ok=True)
            shutil.copyfile(path, target)
            target.chmod(0o644)
        stage.rename(dest)
    return len(files)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path, nargs="?")
    args = parser.parse_args()
    try:
        count = (bundle(args.source, args.destination) if args.destination is not None
                 else len(collect(args.source)))
        print(f"Local installation: {count} files")
    except (OSError, ValueError) as error:
        parser.exit(1, f"game data: {error}\n")


if __name__ == "__main__":
    main()
