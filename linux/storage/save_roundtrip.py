#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Reopen a save, compare every subsequent step and inspect saves without loading."""
import os
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory


def run(command, directory, status=0, **env):
    result = subprocess.run(command, cwd=directory, capture_output=True, text=True, timeout=12,
                            env={**os.environ, "TZ": "UTC0", **env})
    if result.returncode != status:
        raise AssertionError(f"{command}: {result.returncode}\n{result.stdout}\n{result.stderr}")
    return result.stdout


def test_map_cache(program, directory):
    cache = directory / "RmCache"
    cache.mkdir()
    (cache / "Extra.mmp").mkdir()
    locked = cache / "locked.mmp"
    locked.write_bytes(b"locked")
    os.utime(locked, (1000000000, 1000000000))
    locked.chmod(0o444)
    for i in range(72):
        leaf = cache / f"{i:02}.MmP"
        leaf.write_bytes(b"cache")
        os.utime(leaf, (1000000001 + i, 1000000001 + i))
    # FindFirstFileA yields '00.MmP'. Deleting just that name would
    # incorrectly remove the file in the parent directory.
    original = directory / "00.MmP"
    original.write_bytes(b"outside")
    run([program, "--clean-cache"], directory)
    assert original.read_bytes() == b"outside"
    assert locked.read_bytes() == b"locked"
    assert sorted(file.name for file in cache.glob("*.MmP")) == [f"{i:02}.MmP" for i in range(2, 72)]
    assert (cache / "Extra.mmp").is_dir()


def main(program, game):
    with TemporaryDirectory(prefix="ra2-save-") as scratch:
        directory = Path(scratch).resolve() / "game"
        directory.mkdir()
        test_map_cache(program, directory)
        frames = run([program], directory)
        saved = directory / "Roundtrip.sav"
        original = saved.read_bytes()
        saved.chmod(0o400)
        restored = run([program, "--load"], directory)
        if frames != restored or not frames.startswith("235 ") or len(frames.splitlines()) < 10:
            raise AssertionError("infantry motion after loading differs from continuous play")
        print(f"Compared {len(frames.splitlines())} frames after restoring map, house and infantry")
        report = run([game, "--check-save", "roundtrip.SAV"], directory)
        for expected in ("地图存档", "Test house", "campaign 1, scenario 42",
                         "matches the current Linux save version", "LZO blocks"):
            if expected not in report:
                raise AssertionError(f"{expected} absent in {report}")
        if original != saved.read_bytes():
            raise AssertionError("inspecting a save modified it")
        run([game, "--check-save", "missing.sav"], directory, 1)
        (directory / "bad.sav").write_bytes(original[:len(original) // 2])
        run([game, "--check-save", "bad.sav"], directory, 1)
        with (directory / "oversize.sav").open("wb") as huge:
            huge.truncate(129 << 20)
        run([game, "--check-save", "oversize.sav"], directory, 1)

        external = directory.parent / "外部 存档" / "测试 One.SaV"
        external.parent.mkdir()
        external.write_bytes(original)
        external.chmod(0o400)
        run([program, "--inspect", external.with_suffix(".sav")], directory)
        if run([game, "--check-save", external], directory) != report:
            raise AssertionError("absolute save inspection differs from local inspection")
        if external.read_bytes() != original or saved.read_bytes() != original:
            raise AssertionError("preview or verification modified a read-only save")
        if "Windows save" not in run([game, "--check-save", "win.sav"], directory):
            raise AssertionError("Windows version was not reported")
        run([game, "--check-save", "broken.sav"], directory, 1)
        menu = run([game, "--self-test", "--menu"], directory, RA2_TEST_SAV_FILE=str(external))
        if "read-only save preview and verification OK" not in menu or external.read_bytes() != original:
            raise AssertionError("save menu failed")
        link = directory / "save-link.sav"
        link.symlink_to(external)
        run([game, "--check-save", link], directory, 1)
        alias = directory / "directory-link"
        alias.symlink_to(external.parent, target_is_directory=True)
        run([game, "--check-save", alias / external.name], directory, 1)


if __name__ == "__main__":
    main(*[Path(arg).resolve(strict=True) for arg in sys.argv[1:]])
