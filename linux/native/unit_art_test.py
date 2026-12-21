#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare actual tactical pixels and simulation traces across local unit art changes."""
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from bootstrap_test import archive, hva  # noqa: E402
from screen_capture_test import inspect  # noqa: E402
from unit_art import write, CONFIG  # noqa: E402


def check(exe, root):
    game = root/"本地图像 与模型"
    game.mkdir()
    env = dict(os.environ, HOME=str(root), XDG_DATA_HOME=str(root/"data"), XDG_CONFIG_HOME=str(root/"config"),
               SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy",
               RA2_CONFIG_READONLY="0")
    for key in ("RA2_TEST_TRIAL_STORE", "RA2_TEST_SCREENSHOT", "RA2_TEST_SLOT", "RA2_TEST_REPLAY_EXIT"):
        env.pop(key, None)

    def run(*args, **opts):
        proc = subprocess.run([exe, "--game-dir", game, "--mission-test", "--self-test", *args],
                              cwd=root, env=dict(env, **opts), stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, timeout=125, text=True)
        log = proc.stdout
        if proc.returncode or any(k in log for k in ("Sanitizer", "runtime error:", "Traceback")):
            raise AssertionError(f"{args}: {proc.returncode}\n{log[-1400:]}")
        return log

    def frame(name, *labels):
        before = set((root/"data").rglob("SCRN*.pcx"))
        log = run("--example", name, RA2_TEST_SCREENSHOT="1")
        files = sorted(set((root/"data").rglob("SCRN*.pcx")) - before)
        assert len(files) == 3, log[-700:]
        for label in labels:
            assert re.search(rf"ra2: {label}.*draws [1-9]", log), log[-700:]
        return inspect(files[0], 800, 600)

    harbour = frame("harbour")
    plain = frame("relief")
    write(game)
    names = {p.name: p.read_bytes() for p in game.iterdir()}
    ini = game/"TRIALART.INI"
    art = game/"ART.INI"
    wing = b"[UnitArt]\r\nKite=MissingWing\r\n[AircraftModels]\r\nKite=TWIN\r\n"
    robot = b"[InfantryImages]\r\nWalker=BEACON\r\n"
    radio = b"[Radio]\r\nImage=BEACON\r\nSequence=BotSteps\r\n"
    ini.write_bytes(wing)
    flight = frame("harbour", "Kite model TWIN")
    assert flight != harbour, "no change in the aircraft on the tactical display"
    (game/"TWIN.HVA").write_bytes(hva(2))
    assert frame("harbour") == harbour  # wrong number of layers
    (game/"TWIN.HVA").write_bytes(names["TWIN.HVA"])
    # Only ART.INI is present. An explicit infantry sheet still wins over UnitArt.
    art.write_bytes(names["ART.INI"] + radio + b"[Repair]\r\nImage=MENDER\r\nSequence=BotSteps\r\n")
    ini.write_bytes(b"[UnitArt]\r\nWalker=MENDER\r\n[InfantryImages]\r\nWalker=Radio\r\n")
    one = frame("relief", "Walker infantry BEACON, frames 88, shadows 1")
    ini.write_bytes(b"[UnitArt]\r\nFixer=Repair\r\n")
    two = frame("relief", "Fixer infantry MENDER")
    ini.write_bytes(CONFIG)
    both = frame("relief", "Walker infantry BEACON", "Fixer infantry MENDER")
    assert len({plain, one, two, both}) == 4, "missing infantry graphics"
    ports = frame("harbour", "Kite model TWIN", "Fixer infantry MENDER")
    assert ports != flight
    print("Both infantry types and aircraft visible on the tactical display; wrong HVA kept default", flush=True)

    ini.write_bytes(robot)
    for bad in (b"0,0,0", b"-1,1,0", b"0,1,13", b"87,2,0", b"0,9999999999999,0"):
        art.write_bytes(b"[BEACON]\r\nSequence=Odd\r\n[Odd]\r\nReady="+bad+b"\r\nGuard="+bad+b"\r\n")
        assert frame("relief") == plain
    art.write_bytes(names["ART.INI"])
    # An empty shadow frame skips only that overlay. Keep the actual
    # soldier, even if all of its masks are empty.
    sheet = names["BEACON.SHP"]
    (game/"BEACON.SHP").write_bytes(sheet[:8+88*24] + bytes(88*24) + sheet[8+176*24:])
    assert frame("relief", "Walker infantry BEACON") != plain
    (game/"BEACON.SHP").write_bytes(names["BEACON.SHP"][:110])
    assert frame("relief") == plain
    # Missing or malformed mask for a displayed frame must not reach a blitter.
    (game/"BEACON.SHP").write_bytes(names["BEACON.SHP"][:8+176*24+88*64*64])
    assert frame("relief") == plain
    for name in names:
        (game/name).unlink()
    files = dict(names)
    files["RULESMD.INI"] = (b"[InfantryTypes]\r\n1=Operator\r\n[Operator]\r\nImage=Radio\r\n"
                            b"[AircraftTypes]\r\n1=Survey\r\n[Survey]\r\nImage=Wing\r\n")
    files["ARTMD.INI"] = files.pop("ART.INI") + radio + b"[Wing]\r\nVoxel=yes\r\nImage=TWIN\r\n"
    pack = game/"Ra2Md.mix"
    pack.write_bytes(archive({"LOCALMD.MIX": archive(files)}))
    assert frame("relief") == plain  # no loose opt-in
    ini.write_bytes(b"[UnitArt]\r\nWalker=Operator\r\nFixer=MENDER\r\nKite=Survey\r\n")
    assert frame("relief") == both and frame("harbour") == ports
    print("Malformed actions and frames kept defaults; nested MIX and ART redirect match loose files", flush=True)

    def traces(log, prefix):
        return [line for line in log.splitlines() if line.startswith(prefix)]

    for args, length in ((("--flight",),500), (("--base-battle","--air-support","--starting-units","5"),510)):
        ini.write_bytes(CONFIG)
        rec = root/(args[0][2:]+".rec")
        saved = run(*args, RA2_TEST_TRIAL_STORE="write")
        live = run(*args, "--record-file", rec)
        if args[0] == "--flight":
            assert re.search(r"Kite model TWIN, draws [1-9]", saved), saved[-750:]
            assert re.search(r"Kite model TWIN, draws [1-9]", live), live[-750:]
        else:
            assert re.search(r"Walker infantry BEACON.*draws [1-9]", saved), saved[-750:]
            assert re.search(r"Walker infantry BEACON.*directions [2-8], walking [1-9]", live), live[-750:]
            assert " guards 5 infantry 4 aircraft 0 " in saved
        data = rec.read_bytes()
        assert all(token not in data for token in (b"BEACON",b"MENDER",b"TWIN.VXL",str(game).encode()))
        ini.unlink()
        restored = run(*args, RA2_TEST_TRIAL_STORE="read")
        replay = run("--replay-file",rec)
        disk, steps = traces(saved,"disk frame "), traces(live,"step ")
        assert len(disk) == 35 and disk == traces(restored,"disk frame ")
        assert len(steps) == length and steps == traces(replay,"step ")
        for log in (restored, replay):
            assert "Walker infantry " not in log and "Kite model " not in log
        print(f"{args}: {len(disk)} save frames and {len(steps)} replay frames identical without art", flush=True)


if __name__ == "__main__":
    with TemporaryDirectory(prefix="trial unit art ") as folder:
        check(Path(sys.argv[1]).resolve(strict=True), Path(folder))
