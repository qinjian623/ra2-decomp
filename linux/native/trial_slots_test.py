#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Drive F7/F8 in fresh trial processes, including both campaign missions."""
from pathlib import Path
from tempfile import TemporaryDirectory
import os
import subprocess
import sys


def check(exe, root):
    script = Path(__file__).resolve().with_name("mission_test.py")
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
               XDG_CONFIG_HOME=str(root / "profile"), XDG_DATA_HOME=str(root / "data"))
    folder = root / "data" / "ra2-decomp" / "trials"
    first, second = "拂晓 一队", "海岸 '二队'"

    def run(operation, name, *args, menu=False):
        writing = operation in ("write", "cancel", "campaign", "delete", "cancel-delete")
        cmd = [sys.executable, script, "--interactive", exe, "--self-test",
               "--language", "zh" if writing else "en", *args]
        child = dict(env, RA2_TEST_SLOT=name or "", RA2_TEST_TRIAL_STORE=operation,
                     RA2_CONFIG_READONLY="0" if writing else "1")
        if not name:
            child.pop("RA2_TEST_SLOT")
        if menu:
            child["RA2_TEST_SLOT_MENU"] = "1"
        result = subprocess.run(cmd, env=child, cwd=root, capture_output=True, text=True, timeout=115)
        text = result.stdout + result.stderr
        campaign_menu = operation == "campaign" and menu
        expected = "scenario CAMPAIGN COMPLETE" if campaign_menu else (
            "relay, load and win OK" if operation == "campaign" else f"disk test {operation} OK")
        if (result.returncode or expected not in text or "Sanitizer" in text or
                "runtime error:" in text or "Traceback" in text):
            raise AssertionError(f"{args} {operation}: {result.returncode}\n{text[-1800:]}")
        if campaign_menu:
            assert "options save 0 load 0" in text and "options save 0 load 1" in text, text
            assert "campaign 2 PART02.MAP, frame 4, relay 1, credits 10000" in text, text
            assert "reached mission 3 of 3" in text, text
        elif operation in ("campaign", "chapter"):
            assert "campaign 2 INTERCEPT.MAP, frame 4, relay 1, credits 17000" in text
        return [line for line in text.splitlines() if line.startswith("disk frame ")]

    def save(name, *args):
        before = set(folder.glob("*.slots/*.zip"))
        frames = run("write", name, *args)
        new, = set(folder.glob("*.slots/*.zip")) - before
        assert new.stat().st_mode & 0o077 == 0 and len(frames) == 35
        return new, frames

    run("missing", first)
    assert not folder.exists()
    original, turns = save(first)
    backup, _ = save(second)
    assert original.parent == backup.parent and original != backup
    other_data = backup.read_bytes()
    old_data, old_time = original.read_bytes(), original.stat().st_mtime_ns
    assert run("read", first) == turns
    run("cancel", first)
    run("readonly", first)
    assert original.read_bytes() == old_data and original.stat().st_mtime_ns == old_time
    assert run("write", first) == turns
    assert original.stat().st_mtime_ns > old_time and backup.read_bytes() == other_data
    assert run("read", second) == turns
    print("Two named saves, Chinese input, selection, read-only, cancellation and overwrite passed")

    original.write_bytes(other_data)
    run("reject", first)
    original.write_bytes(old_data[:512])
    run("reject", first)
    original.write_bytes(old_data)
    quick_frames = run("write", None)
    quick, = folder.glob("*.zip")
    quick_data = quick.read_bytes()
    assert original.read_bytes() == old_data and backup.read_bytes() == other_data
    for args in (("--production",), ("--flight",), ("--naval",), ("--base-battle",),
                 ("--flight", "--engine-sidebar"), ("--naval", "--engine-sidebar"),
                 ("--base-battle", "--air-support"), ("--skirmish",), ("--campaign",)):
        name = second if "--engine-sidebar" in args else first
        path, frames = save(name, *args)
        data = path.read_bytes()
        assert run("read", name, *args) == frames
        assert path.read_bytes() == data and backup.read_bytes() == other_data
        print(f"{' '.join(args)}: 35 frames match after F7, exit and F8")
    run("campaign", second, "--campaign")
    run("chapter", second, "--campaign")
    assert quick.read_bytes() == quick_data
    print("Read-only F8 restored chapter 2, the active relay and 17000 credits from a new process")
    # Alternate between the original options buttons and the F7/F8 shortcuts.
    third = "河边 增援"
    wide = ("--resolution", "1280x720")
    assert run("write", third, *wide, menu=True) == turns
    assert run("read", third) == turns
    assert run("read", first, *wide, menu=True) == turns
    assert run("read", "/F6", menu=True) == quick_frames
    assert run("read", "/F6") == quick_frames
    added = original.parent / (third.encode().hex() + ".zip")
    contents = added.read_bytes()
    run("cancel-delete", third, *wide, menu=True)
    run("readonly-delete", third, menu=True)
    assert added.read_bytes() == contents
    run("delete", third, *wide, menu=True)
    assert not added.exists() and quick.read_bytes() == quick_data
    run("delete", "/F6", menu=True)
    assert not quick.exists() and backup.read_bytes() == other_data and original.read_bytes() == old_data
    print("Esc saves survive exit. F8, F6, deletion, read-only and cancellation share the same slots.")
    run("campaign", second, "--sample-campaign", menu=True)
    print("Saving blocked before frame 4 and after victory. Loaded chapter two and finished the campaign.")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="trial 命名存档 ") as directory:
        check(Path(sys.argv[1]).resolve(strict=True), Path(directory))
