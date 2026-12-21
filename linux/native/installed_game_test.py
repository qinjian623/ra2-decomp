#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Use an independent set of local campaign data, without retail files."""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from mission_test import fixtures  # noqa: E402


def test(exe, root):
    game = root / "游戏 文件"
    game.mkdir()
    fixtures(game)
    data = root / "本地 保存"
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy",
               SDL_RENDER_DRIVER="software", RA2_CONFIG_READONLY="1",
               XDG_CONFIG_HOME=str(root/"config"), XDG_DATA_HOME=str(data), HOME=str(root))

    def run(*args, code=0):
        before = {p.name:p.read_bytes() for p in game.iterdir() if p.is_file()}
        result = subprocess.run([exe, "--game-dir", game, *args], cwd=root, env=env, timeout=85,
                                capture_output=True, text=True, errors="replace")
        log = result.stdout + result.stderr
        if result.returncode != code or "Sanitizer" in log or "runtime error:" in log:
            raise AssertionError((args, result.returncode, log[-1800:]))
        assert before == {p.name:p.read_bytes() for p in game.iterdir() if p.is_file()}
        return log

    run("--play-campaign", code=64)
    run("--play-campaign", "../outside", code=64)
    run("--resume-campaign", "TestMission", code=13)
    run("--self-test", "--play-campaign", "NoSuchMission", code=11)
    report = run("--self-test", "--play-campaign", "TestMission")
    assert "MISSION.MAP" in report and "stopped at frame 120" in report, report
    # A base side can have all the required graphics in one file.
    (game/"sidec01.mix").write_bytes((game/"sidec01md.mix").read_bytes())
    (game/"sidec01md.mix").unlink()
    report = run("--play-campaign", "testmission", "--self-test")
    assert "stopped at frame 120" in report, report
    # Input is a campaign name, never a path, even with a custom index.
    (game/"BATTLEMD.INI").write_bytes(b"[Battles]\r\n0=Bad\r\n[Bad]\r\nScenario=../WRONG.MAP\r\n")
    run("--self-test", "--play-campaign", "Bad", code=11)
    assert not list(data.rglob("*.sav"))
    print("Installed campaign, optional side graphics and isolated profile OK")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2-installed-") as temp:
        test(Path(sys.argv[1]).resolve(), Path(temp))
