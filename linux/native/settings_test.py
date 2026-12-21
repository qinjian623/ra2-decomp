#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check real CCINIClass options and user preferences across fresh processes."""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

with TemporaryDirectory() as home:
    exe = Path(sys.argv[1]).resolve()
    root = Path(home) / "安装 Game"
    root.mkdir()
    empty = Path(home) / "empty"
    empty.mkdir()
    for mode in ("defaults", "restored", "reset-keys"):
        env = dict(os.environ, XDG_CONFIG_HOME=str(empty / "cfg"), SDL_AUDIO_DRIVER="dummy",
                   RA2_CONFIG_READONLY="0")
        subprocess.run([exe, mode], env=env, cwd=empty, check=True, timeout=10)
        assert not (empty / "KeyboardMD.ini").exists()
    (root / "KEYboardMD.ini").write_bytes(
        b"[Hotkey]\r\nStopObject=75\r\nGuardObject=71\r\nDeployObject=578\r\nUnknownCommand=76\r\n")
    (root / "Ra2Md.INI").write_bytes(
        b"[Options]\r\nGameSpeed=18\r\nToolTips=no\r\nScrollRate=5\r\nScrollMethod=-1\r\nDifficulty=2\r\n"
        b"[Video]\r\nScreenWidth=1024\r\nScreenHeight=768\r\n"
        b"[Audio]\r\nVoiceVolume=0.2\r\nSoundVolume=0.3\r\nIsScoreRepeat=yes\r\nIsScoreShuffle=yes\r\n"
        b"[Network]\r\nDestNet=01.02.03.04.ff.ff.ff.ff.ff.ff\r\n")
    chosen = Path(home) / "游戏 文件"
    chosen.mkdir()

    # Only display choices should survive an import. Select two directories
    # differing only by case, with no need to write inside either one.
    library = Path(home) / "素材 Library"
    library.mkdir()
    other = Path(home) / "素材 library"
    other.mkdir(exist_ok=True)
    library.chmod(0o555)

    def art(folder, file, readonly=False):
        env = dict(os.environ, XDG_CONFIG_HOME=home, RA2_CONFIG_READONLY=str(int(readonly)))
        subprocess.run([exe, "art-profile", folder, file], cwd=root, env=env, check=True, timeout=10)
        assert not list(folder.iterdir())

    picked = Path(home) / "临时选择.InI"
    picked.write_bytes(b"[UnitArt]\r\nPost=Quarters\r\nExtra=IgnoreThis\r\n"
                       b"[BuildingShadows]\r\nPost=No\r\n[Unrelated]\r\nKey=IgnoreThis\r\n")
    art(library, picked)
    assert b"IgnoreThis" not in (Path(home) / "ra2-decomp/registry").read_bytes()
    picked.unlink()
    art(library, "read")
    if not other.samefile(library):
        art(other, "-")
    readonly = Path(home) / "readonly.ini"
    readonly.write_bytes(b"[UnitArt]\nPost=Second\n")
    art(library, readonly, readonly=True)
    bad = Path(home) / "bad.ini"
    for contents in (b"[Anything]\nPost=Second\n", b"[UnitArt]\nPost=../Second\n",
                     b"[UnitArt]\nPost=Second\n[BuildingShadows]\nPost=maybe\n",
                     b"[UnitArt]\nPost=Second\0\n", b"[UnitArt]\nPost=Second\n;" + b"x"*65536):
        bad.write_bytes(contents)
        art(library, bad)
    art(library, "reset")
    art(library, "-")

    # The first per-unit edit starts from the loose profile, independent
    # of spelling. Editing one role keeps the rest after a restart.
    gallery = Path(home) / "本地 选图"
    gallery.mkdir()
    sample = gallery / "tRialArt.InI"
    original = (b"[BuildingImages]\nHub=OUTPOST\nPost=OLD\n[Cameos]\nPost=ICON\n"
                b"[BuildingBuildups]\nPost=BUILD\n[BuildingShadows]\nHub=yes\nPost=no\n"
                b"[Unrelated]\nExtra=No\n")
    sample.write_bytes(original)
    gallery.chmod(0o555)
    for mode in ("unit", "unit-read", "unit-clear", "-"):
        env = dict(os.environ, XDG_CONFIG_HOME=home, RA2_CONFIG_READONLY="0")
        subprocess.run([exe, "art-profile", gallery, mode], cwd=root, env=env, check=True, timeout=10)
        assert list(gallery.iterdir()) == [sample] and sample.read_bytes() == original
    gallery.chmod(0o755)

    def folder(mode, expected, target=chosen):
        env = dict(os.environ, XDG_CONFIG_HOME=home, RA2_CONFIG_READONLY=str(int(mode == "temporary")))
        subprocess.run([exe, mode, expected, target], env=env, cwd=root, check=True, timeout=10)

    folder("select", root)
    folder("restore", chosen)
    folder("explicit", root)
    folder("temporary", chosen, empty)
    folder("restore", chosen)
    chosen.rmdir()
    folder("restore", root)
    chosen.mkdir()
    folder("restore", chosen)
    snapshot = {f.name: f.read_bytes() for f in root.iterdir()}
    trial = Path(home) / "temporary mission"
    trial.mkdir()
    keyboard = b"[Hotkey]\r\nToggleRepair=75\r\nToggleSell=76\r\n"
    (trial / "KeyboardMD.ini").write_bytes(keyboard)

    def from_menu(mode, cwd=trial, **extra):
        env = dict(os.environ, XDG_CONFIG_HOME=home, SDL_AUDIO_DRIVER="dummy",
                   RA2_CONFIG_READONLY="1", RA2_TRIAL_GAME_DIR=str(root))
        env.pop("RA2_TRIAL_DIFFICULTY", None)
        env.pop("RA2_TRIAL_MENU_SETTINGS", None)
        env.update(extra)
        proc = subprocess.run([exe, mode], env=env, cwd=cwd, capture_output=True, text=True, timeout=10)
        if proc.returncode or "Sanitizer" in proc.stderr or "runtime error" in proc.stderr:
            raise AssertionError(f"{mode}: {proc.returncode}\n{proc.stdout}{proc.stderr}")
        assert {f.name: f.read_bytes() for f in root.iterdir()} == snapshot
        assert {f.name: f.read_bytes() for f in trial.iterdir()} == {"KeyboardMD.ini": keyboard}
        return proc.stdout

    # First run has a saved folder but no Options or Hotkey profile.
    from_menu("switch", root, RA2_TEST_SECOND_FOLDER=str(trial))
    from_menu("installed")
    from_menu("installed-network")
    for mode in ["initial", "save", "read", "movie", "network", "readonly", "trial-readonly", "read", "trial", "resume",
                 "clear-trial", "cleared", "reset", "clear-menu", "cleared"]:
        env = dict(os.environ, XDG_CONFIG_HOME=home, SDL_AUDIO_DRIVER="dummy",
                   RA2_CONFIG_READONLY="1" if mode in ("initial", "readonly", "trial-readonly") else "0")
        proc = subprocess.run([exe, mode], env=env, cwd=root, capture_output=True, text=True, timeout=10)
        if proc.returncode or "Sanitizer" in proc.stderr or "runtime error" in proc.stderr:
            raise AssertionError(f"{mode}: {proc.returncode}\n{proc.stdout}{proc.stderr}")
        assert {f.name: f.read_bytes() for f in root.iterdir()} == snapshot
        if mode == "save":
            from_menu("skirmish-write", RA2_CONFIG_READONLY="0")
            from_menu("skirmish-read")
            from_menu("skirmish-read")
            from_menu("network")
            output = from_menu("read-only-edits", root)
            edits = output.split("BEGIN-EDITS\n", 1)[1].split("END-EDITS", 1)[0]
            assert "StopObject=0" in edits and "GameSpeed=4" in edits
            assert not any(key in edits for key in ("DeployObject", "SoundVolume", "ScrollRate", "Video", str(root)))
            from_menu("edited", RA2_TRIAL_MENU_SETTINGS=edits)
            from_menu("edited-network", RA2_TRIAL_MENU_SETTINGS=edits)
            from_menu("edited-explicit", RA2_TRIAL_MENU_SETTINGS=edits, RA2_TRIAL_DIFFICULTY="2")
    folder("forget", chosen)
    folder("restore", root)
    assert not list(chosen.iterdir())
