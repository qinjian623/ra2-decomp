#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Match engine frames across launches, exercise F6/F10 and check rejected archives."""
from pathlib import Path
from tempfile import TemporaryDirectory
from io import BytesIO
from struct import unpack_from
from zipfile import ZipFile
import os
import re
import subprocess
import sys

sys.dont_write_bytecode = True


def check_publication(root):
    """Exercise the save and replay writers without starting the game."""
    import errno
    from types import SimpleNamespace
    from unittest.mock import patch
    import file_output
    import trial_record
    import trial_store

    def blocked(code):
        return OSError(code, os.strerror(code))

    # Exercise real renameat2 with both errors used by non-linking volumes.
    scratch = root / "trial.disk"
    payload = bytes(range(256)) * 8
    scratch.write_bytes(payload)
    save = trial_store.named_slot(root / "solo-test.zip", "第 1 关")
    with patch.object(trial_store, "SCRATCH", scratch), patch.dict(os.environ, RA2_CONFIG_READONLY="0"):
        with patch.object(os, "link", side_effect=blocked(errno.EOPNOTSUPP)):
            assert trial_store.write(save, replace=False) == 0
        scratch.unlink()
        assert trial_store.read(save) == 0 and scratch.read_bytes() == payload
        assert list(save.parent.iterdir()) == [save]

    replay = root / "演练 1.rec"
    args = SimpleNamespace(record_file=replay, replay_file=None, resume=False)
    recording = trial_record.TrialRecording(args, root)
    recording.stream.write_bytes(b"orders")
    (root / "RECORD.SPD").write_bytes(b"3")
    recording.meta = dict(setup={}, kind="solo", credits=10000, difficulty="normal", starts=None, sight="clear")
    with patch.object(os, "link", side_effect=blocked(errno.EPERM)):
        recording.publish()
    recording.stream.unlink()
    with replay.open("rb") as source:
        assert trial_record.read(source, recording.stream) == recording.meta
    assert recording.stream.read_bytes() == b"orders"

    def rejected(code, *, race=False):
        target = root / "并发 保存.rec"
        failure = blocked(code)
        before = set(root.iterdir())
        try:
            with patch.object(os, "link", side_effect=failure), trial_store.output_file(target) as pending:
                pending.write(b"late")
                if race:
                    target.write_bytes(b"first")
        except OSError as exc:
            if race:
                assert isinstance(exc, FileExistsError)
            else:
                assert exc is failure
        else:
            raise AssertionError(f"unexpected publication after link error {code}")
        if race:
            assert target.read_bytes() == b"first"
            target.unlink()
        assert set(root.iterdir()) == before

    # A writer wins while our file is still being filled. The rename must
    # refuse to replace it. Missing libc support retains the link exception.
    rejected(errno.EOPNOTSUPP, race=True)
    with patch("ctypes.CDLL", return_value=object()):
        rejected(errno.ENOSYS)
    # A grouped export must roll back the new map if its settings file
    # was saved by someone else. Do not leave the temporary names behind.
    first = root / "河谷.map"
    other = root / "地图设置.sed"
    other.write_bytes(b"earlier")
    before = set(root.iterdir())
    try:
        with patch.object(os, "link", side_effect=blocked(errno.EOPNOTSUPP)):
            file_output.write_group([(first, b"field"), (other, b"later")])
    except FileExistsError:
        assert set(root.iterdir()) == before and other.read_bytes() == b"earlier"
    else:
        raise AssertionError("overwrote an existing map setting")

    with patch.object(file_output, "rename_new") as rename:
        for code in (errno.EEXIST, errno.EXDEV, errno.EROFS, errno.EACCES, errno.ENOSPC):
            rejected(code)
        rename.assert_not_called()
    print("Trial save and replay publication without hard links and no-clobber races OK")


def broken_contents(archive):
    with ZipFile(BytesIO(archive)) as package:
        save = bytearray(package.read("turn.sav"))
    # Our compound writer uses 512-byte sectors, 128-byte directory entries
    # and large streams outside the mini FAT. Zero only the packed block size.
    entry = save.index("CONTENTS\0".encode("utf-16le"))
    assert entry % 128 == 0 and save[entry + 66] == 2
    sector, size = unpack_from("<II", save, entry + 116)
    start = (sector + 1) * 512
    assert size >= 4096 and start + size <= len(save) and any(save[start:start+4])
    save[start:start+4] = bytes(4)
    return save


def check(exe, root, movement=None, *, channel=None, islands=False):
    from scout_map_test import field

    script = Path(__file__).resolve().with_name("mission_test.py")
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
               XDG_CONFIG_HOME=str(root / "profile"), XDG_DATA_HOME=str(root / "data"))
    env.pop("RA2_TEST_MOVEMENT", None)
    if movement:
        env["RA2_TEST_MOVEMENT"] = movement
    folder = root / "data" / "ra2-decomp" / "trials"

    def run(operation, *args):
        cmd = [sys.executable, script, "--interactive", exe, "--self-test", *args]
        result = subprocess.run(cmd, env=dict(env, RA2_TEST_TRIAL_STORE=operation,
                                RA2_CONFIG_READONLY="1" if operation == "readonly" else "0"),
                                cwd=root, capture_output=True, text=True, timeout=130 if channel else 40)
        text = result.stdout + result.stderr
        if (result.returncode or f"disk test {operation} OK" not in text or "Sanitizer" in text or
                "runtime error:" in text or "Traceback" in text):
            raise AssertionError(f"{cmd} {operation}: {result.returncode}\n{text[-2600:]}")
        return [line for line in text.splitlines() if line.startswith("disk frame ")]

    def compare(*args, blue=False, load_args=None):
        before = set(folder.glob("*.zip"))
        # Restoring this game should not require choosing its side again.
        launch = (*args, "--side", "blue") if blue else args
        saved = run("write", "--language", "zh", *launch)
        if blue:
            assert saved and all(" side 1 " in line for line in saved)
        new, = set(folder.glob("*.zip")) - before
        original = new.read_bytes()
        assert new.stat().st_mode & 0o077 == 0
        loaded = run("read", "--language", "en", *(args if load_args is None else load_args))
        count = 165 if movement else 700 if islands else 500 if channel or "--strait" in args else 35
        assert len(saved) == len(loaded) == count, (len(saved), len(loaded))
        for live, restored in zip(saved, loaded):
            assert live == restored, (live, restored)
        assert new.read_bytes() == original
        if movement:
            # Frame 35 is in the middle of the teleport delay or dig-in.
            # Check the order actually executed and finished on both runs.
            coords = [tuple(map(int, line.split(" unit ")[1].split()[:3])) for line in saved]
            assert coords[0] == (4992, 5248, 0) and coords[-1] == (4224, 4736, 0)
            if movement == "warp":
                assert " frozen 1 warping 1 " in saved[0] and " frozen 0 warping 0 " in saved[-1]
                assert all(p == coords[0] for p in coords[:31]) and coords[31] == coords[-1]
            else:
                assert " moving 1" in saved[0] and " moving 0" in saved[-1]
                assert next(i + 36 for i, p in enumerate(coords) if p[2] < 0) == 42
                assert min(p[2] for p in coords) == -256
            print(f"{movement}: all {count} frames agree from mid-move save to arrival and combat")
            return new
        if "--crates" in args:
            layouts = {line.split(" crates ")[1].split(" cash ")[0] for line in saved}
            assert len(layouts) == 2, layouts
            before, after = (set(layout.split()) for layout in layouts)
            assert len(before) == len(after) == 5 and len(before & after) == 4, layouts
        if "--redeploy" in args:
            assert all(" mobile " in line and " short 0" in line for line in saved), saved[:2]
        if "--engineers" in args:
            positions = {tuple(line.split(" engineer ")[1].split()[:2]) for line in saved}
            assert len(positions) > 25
        if "--naval-support" in args and not channel:
            positions = {tuple(line.split(" patrol ")[1].split()[:2]) for line in saved}
            assert len(positions) > 25
        if islands:
            # Two landing parties are afloat at the save. Track each soldier
            # on his own ferry and then at the enemy building he attacked.
            cargo = re.findall(r" aboard (\d+) (\d+)", saved[0])
            assert len(cargo) == 2 and len(set(cargo)) == 2, saved[0]
            for ferry, walker in cargo:
                assert f" aboard {ferry} {walker} " in saved[1]
                attacks = [m.groups() for line in saved if
                           (m := re.search(rf" ashore {walker} \d+ \d+ target (\d+) (\d+)", line))]
                assert attacks and any(target == attacks[0][0] and int(hp) < int(attacks[0][1])
                                       for target, hp in attacks)
        elif channel or "--strait" in args:
            # Continue with the same passenger after closing the first game.
            ferry, walker = saved[0].split(" aboard ")[1].split()[:2]
            assert any(f" aboard {ferry} {walker} " in line for line in saved[1:])
            attacks = [line.split(" target ")[1].split()[:2] for line in saved
                       if f" ashore {walker} " in line and " target " in line]
            assert attacks and any(target == attacks[0][0] and int(hp) < int(attacks[0][1])
                                   for target, hp in attacks)
        if "--naval" in args:
            # The fourth unit is the newly launched boat.
            positions = {tuple(line.split(" unit ")[4].split()[:3]) for line in saved}
            assert len(positions) > 25
        if "--air-support" in args or "--flight" in args:
            positions = {tuple(line.split(" aircraft ")[1].split()[:3]) for line in saved}
            assert len(positions) > 25
        print(f"{args}: {count} frames match after F6, exit, F10 and play")
        return new

    if channel:
        source, package = channel
        group = ("--players", "4", "--teams", "1", "2", "2", "2") if islands else ()
        flags = ("--base-battle", "--naval-support", *group, "--battlefield")
        compare(*flags, source, load_args=(*flags, package))
        return

    run("missing")
    assert not folder.exists()
    solo = compare()
    if movement:
        return
    run("missing-quick")
    run("missing-quick", "--production")
    run("missing", "--production")
    # Changing the side panel leaves the generated map and rules untouched.
    factory = compare("--production", load_args=("--production", "--engine-sidebar", "--resolution", "1280x720"))
    factory.unlink()
    factory = compare("--production", "--engine-sidebar", load_args=("--production",))
    run("missing", "--production", "--shields")
    protected = compare("--production", "--shields")
    protected.write_bytes(factory.read_bytes())
    run("reject", "--production", "--shields")
    run("missing", "--production", "--engineers")
    engineer = compare("--production", "--engineers")
    engineer.write_bytes(factory.read_bytes())
    run("reject", "--production", "--engineers")
    run("missing", "--scenario")
    custom = compare("--scenario")
    custom.write_bytes(factory.read_bytes())
    run("reject", "--scenario")
    run("missing", "--flight")
    flight = compare("--flight")
    flight.write_bytes(factory.read_bytes())
    run("reject", "--flight")
    run("missing", "--naval")
    naval = compare("--naval")
    naval.write_bytes(factory.read_bytes())
    run("reject", "--naval")
    fleet = compare("--base-battle", "--naval-support", "--engine-sidebar", blue=True,
                    load_args=("--base-battle", "--naval-support"))
    compare("--base-battle", "--strait", load_args=("--base-battle", "--strait", "--engine-sidebar"))
    compare("--base-battle", "--crates")
    compare("--base-battle", "--redeploy", "--destroy-all", blue=True,
            load_args=("--base-battle", "--redeploy", "--destroy-all", "--engine-sidebar"))
    run("missing", "--base-battle", "--redeploy")
    battle = compare("--base-battle", blue=True, load_args=("--base-battle", "--engine-sidebar"))
    run("missing", "--base-battle", "--players", "3")
    four = compare("--base-battle", "--players", "4", blue=True,
                   load_args=("--base-battle", "--players", "4", "--engine-sidebar"))
    four.write_bytes(battle.read_bytes())
    run("reject", "--base-battle", "--players", "4")
    raid = compare("--base-battle", "--engineers", blue=True,
                   load_args=("--base-battle", "--engineers", "--engine-sidebar"))
    raid.write_bytes(battle.read_bytes())
    run("reject", "--base-battle", "--engineers")
    run("missing", "--base-battle", "--air-support")
    airbase = compare("--base-battle", "--air-support", "--engine-sidebar", blue=True,
                      load_args=("--base-battle", "--air-support"))
    airbase.write_bytes(battle.read_bytes())
    run("reject", "--base-battle", "--air-support")
    compare("--campaign")
    compare("--skirmish", blue=True)
    loose = root / "Trial field.yrm"
    loose.write_bytes(field())
    compare("--skirmish", "--battlefield", loose)
    run("missing", "--skirmish", "--battlefield", loose, "--starts", "2", "1")

    data = solo.read_bytes()
    run("readonly")
    assert solo.read_bytes() == data
    for bad in (data[:100], data[:2048] + bytes([data[2048] ^ 1]) + data[2049:], factory.read_bytes()):
        solo.write_bytes(bad)
        run("reject")
        assert solo.read_bytes() == bad
    # Keep the archive, CFB directory and save metadata intact, including
    # the current engine version. Only the compressed stream is corrupt.
    with ZipFile(solo, "w") as package:
        package.comment = solo.stem.encode("ascii")
        package.writestr("turn.sav", broken_contents(data))
    damaged = solo.read_bytes()
    run("reject")
    assert solo.read_bytes() == damaged
    # A valid archive still needs an engine save that matches this build.
    with ZipFile(solo, "w") as package:
        package.comment = solo.stem.encode("ascii")
        package.writestr("turn.sav", bytes(4096))
    run("reject")
    solo.unlink()
    solo.symlink_to(factory)
    run("unavailable")
    solo.unlink()
    solo.write_bytes(data)
    run("read")
    print("Missing, read-only, truncated, damaged, misplaced and incompatible saves leave the current game intact")


if __name__ == "__main__":
    if sys.argv[2:] != ["--motion"]:
        with TemporaryDirectory(prefix="trial files 测试 ") as directory:
            check_publication(Path(directory))
    if sys.argv[1:] == ["--publish-only"]:
        sys.exit(0)
    for movement in (("warp", "tunnel") if sys.argv[2:] == ["--motion"] else (None,)):
        with TemporaryDirectory(prefix="trial save 测试 ") as directory:
            check(Path(sys.argv[1]).resolve(strict=True), Path(directory), movement)
