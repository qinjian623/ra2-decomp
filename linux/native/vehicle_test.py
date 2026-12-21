#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare vehicle pixels, reloads and replay steps with and without local art."""
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from bootstrap_test import archive, hva  # noqa: E402
from rover_model import rover  # noqa: E402
from screen_capture_test import inspect  # noqa: E402


def check(exe, root):
    game = root / "本地 模型"
    game.mkdir()
    env = dict(os.environ, XDG_CONFIG_HOME=str(root / "config"), XDG_DATA_HOME=str(root / "data"),
               HOME=str(root), SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
               SDL_AUDIO_DRIVER="dummy", RA2_CONFIG_READONLY="0")
    for key in ("RA2_TEST_SCREENSHOT", "RA2_TEST_TRIAL_STORE", "RA2_TEST_SLOT", "RA2_TEST_REPLAY_EXIT"):
        env.pop(key, None)

    def run(*args, **changes):
        result = subprocess.run([exe, "--game-dir", game, "--mission-test", "--self-test", *args],
                                cwd=root, env=dict(env, **changes), stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, timeout=65, text=True)
        if result.returncode or any(s in result.stdout for s in ("Sanitizer", "runtime error:", "Traceback")):
            raise AssertionError(f"{args}: {result.returncode}\n{result.stdout[-1200:]}")
        return result.stdout

    def shot(parts=None):
        before = set((root / "data").rglob("SCRN*.pcx"))
        text = run("--scenario", RA2_TEST_SCREENSHOT="1")
        files = sorted(set((root / "data").rglob("SCRN*.pcx")) - before)
        assert len(files) == 3
        if parts:
            turret, barrel = parts
            assert re.search(rf"Probe model Rover, turret {turret}, barrel {barrel}, draws [1-9]", text), text[-400:]
        else:
            assert "Probe model Rover," not in text, text[-400:]
            if (game / "TrialArt.ini").exists():
                assert "cannot load Probe model in TRIALART.INI, using sprite" in text, text[-400:]
        # Compare every pixel on the battlefield. The sidebar power gauge
        # animates on a wall clock, independently of the simulation frame.
        return inspect(files[0], 800, 600)

    plain = shot()
    ini = game / "TrialArt.ini"
    ini.write_bytes(b"[VehicleModels]\r\nProbe=Rover\r\n")
    files = rover()
    (game / "rover.vxl").write_bytes(files["ROVER.VXL"])
    assert shot() == plain  # missing animation
    (game / "rover.hva").write_bytes(hva(2))
    assert shot() == plain  # two layers in the animation but only one in the model
    (game / "rover.hva").write_bytes(files["ROVER.HVA"])
    body = shot((0, 0))

    # Hold geometry, shadow and house colours fixed. Only the colour index
    # used by the rest of the hull changes. The trial terrain palette marks
    # 192 as black, but this model's palette gives it a visible colour.
    def painted(index, rgb):
        colors = bytearray(768)
        colors[index*3:index*3+3] = bytes(rgb)
        lookup = bytes(range(32)) + bytes([index]) * 224
        (game / "UNITTEM.PAL").write_bytes(colors)
        (game / "VOXELS.VPL").write_bytes(struct.pack("<4i", 16, 31, 32, 0) + colors + lookup * 32)
        return shot((0, 0))

    bright = painted(39, (5, 60, 63))
    high = painted(192, (5, 60, 63))
    assert bright == high, "high palette indices disappeared on the voxel composite surface"
    warm = painted(192, (63, 48, 2))
    # inspect() returns RGB planes. A shadow alone cannot pass this check.
    changed = sum(a != b for a, b in zip(high, warm))
    assert changed >= 3 * 64, f"only {changed} colour channels changed on the hull"
    (game / "UNITTEM.PAL").unlink()
    (game / "VOXELS.VPL").unlink()
    for name in ("ROVERTUR.VXL", "ROVERTUR.HVA"):
        (game / name).write_bytes(files[name])
    turret = shot((1, 0))
    for name in ("ROVERBARL.VXL", "ROVERBARL.HVA"):
        (game / name).write_bytes(files[name])
    ini.write_bytes(b"[UnitArt]\r\nProbe=MissingCar\r\n[VehicleModels]\r\nProbe=Rover\r\n")
    full = shot((1, 1))
    assert len({plain, body, turret, full}) == 4, "missing vehicle part on the captured battlefield"
    for path in game.iterdir():
        if path != ini:
            path.unlink()
    pack = game / "ra2md.mix"
    # The classic INIs and all three model parts live in the same nested MIX.
    files["RULES.INI"] = b"[VehicleTypes]\r\n1=Spotter\r\n[Spotter]\r\nImage=CarBody\r\n"
    files["ART.INI"] = b"[CarBody]\r\nVoxel=yes\r\nImage=Rover\r\n"
    pack.write_bytes(archive({"LOCALMD.MIX": archive(files)}))
    ini.write_bytes(b"[UnitArt]\r\nProbe=Spotter\r\n")
    assert shot((1, 1)) == full
    print("Vehicle body, turret and barrel visible. Nested MIX matches loose files. Sprite fallback OK.", flush=True)

    def trace(text, prefix):
        return [line for line in text.splitlines() if line.startswith(prefix)]

    rec = root / "scout.rec"
    saved = run(RA2_TEST_TRIAL_STORE="write")
    live = run("--record-file", rec)
    assert "Probe model Rover" in saved and "Probe model Rover" in live
    data = rec.read_bytes()
    assert all(token not in data for token in (b"Rover", b"Spotter", b"CarBody", str(game).encode()))
    pack.unlink()
    ini.unlink()
    loaded = run(RA2_TEST_TRIAL_STORE="read")
    replay = run("--replay-file", rec)
    assert "Probe model " not in loaded and "Probe model " not in replay
    assert len(trace(saved, "disk frame ")) == 35 and trace(saved, "disk frame ") == trace(loaded, "disk frame ")
    assert len(trace(live, "step ")) == 300 and trace(live, "step ") == trace(replay, "step ")
    print("Removing all models preserved 35 save steps and 300 replay steps.")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="trial vehicle art ") as folder:
        check(Path(sys.argv[1]).resolve(strict=True), Path(folder))
