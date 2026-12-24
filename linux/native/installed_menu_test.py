#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the installed menu CLI with generated files and a separate player."""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from engine_menu_test import fixtures  # noqa: E402


def snapshot(root):
    return {p.relative_to(root): p.read_bytes() if p.is_file() else None
            for p in root.rglob("*")}


def check(exe, root):
    game = root / "安装 目录"
    game.mkdir()
    player = root / "player"
    player.mkdir()
    env = dict(os.environ, HOME=str(player), XDG_CONFIG_HOME=str(player / "config"),
               XDG_DATA_HOME=str(player / "data"), XDG_CACHE_HOME=str(player / "cache"))
    env.pop("RA2_CONFIG_READONLY", None)  # Detect writes even when CI uses read-only settings.

    def run(*args):
        before = snapshot(root)
        result = subprocess.run([exe, "--game-dir", game, *args], cwd=root, env=env,
                                capture_output=True, text=True, errors="replace", timeout=80)
        log = result.stdout + result.stderr
        assert before == snapshot(root), "menu test changed the installation or player profile"
        assert "Sanitizer" not in log and "runtime error:" not in log, log[-1800:]
        return result.returncode, log

    code, log = run("--self-test", "--original-menu")
    assert code == 2 and "RA2MD.MIX" in log, (code, log[-1800:])
    fixtures(game)
    # Make accidental music initialization observable even without a soundtrack.
    (game / "THEMEMD.INI").write_bytes(b"[Themes]\r\n")
    code, log = run("--original-menu", "--self-test")
    assert code == 0 and "original menu self-test OK" in log, (code, log[-1800:])
    print(log.strip())


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2-installed-menu-") as folder:
        check(Path(sys.argv[1]).resolve(), Path(folder))
