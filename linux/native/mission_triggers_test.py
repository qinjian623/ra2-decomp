#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check staged mission objectives with the generated units and original engine."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from mission_technology import Technology  # noqa: E402
from trial_scenario import check_script, parse  # noqa: E402


TRAINING = (Path(__file__).resolve().parents[1] / "examples" / "training.map").read_text(encoding="utf-8")


def parser_checks(root):
    # The same name can have different type IDs in different missions.
    for extra, watch in (("", 5), ("5=Pad\n6=Dock\n", 7)):
        (root / "rulesmd.ini").write_text(
            "[BuildingTypes]\n0=Hub\n1=Post\n2=Works\n3=Plant\n4=Power\n"
            f"{extra}{watch}=Watch\n[VehicleTypes]\n0=Probe\n1=Collector\n"
            "[InfantryTypes]\n0=Walker\n1=Fixer\n[AircraftTypes]\n0=Kite\n", encoding="ascii")
        tech = Technology(root)
        tech.enabled = {"Defenses", "Aircraft", "Engineers"}
        ini = parse(TRAINING.encode())
        ini["Events"]["00000003"] = "4,19,0,Watch,20,0,Collector,21,0,Fixer,22,0,Kite"
        check_script(ini, None, None, tech)
        assert ini["Events"]["00000001"] == f"1,32,0,{watch}"
        assert ini["Events"]["00000003"] == f"4,19,0,{watch},20,0,1,21,0,1,22,0,0"

    for old, new, error in (
            ("53,2,00000003", "53,2,00000013", "trigger target"),
            ("54,2,00000002", "54,2,FFFFFFFF", "trigger target"),
            ("53,2,00000003", "53,0,00000003", "trigger target"),
            ("00000013=0,Train,00000003", "", "trigger target"),
            ("21,0,Walker", "21,0,Probe", "InfantryTypes"),
            ("21,0,Walker", "22,0,Missing", "AircraftTypes"),
            ("21,0,Walker", "20,0,Launch", "Technology/Navy=yes"),
            ("32,0,Watch", "32,1,Watch", "production target")):
        try:
            check_script(parse(TRAINING.replace(old, new).encode()), None, None, tech)
        except ValueError as exc:
            assert error in str(exc), exc
        else:
            raise AssertionError((old, new))


def test(game, folder):
    root = folder / "训练"
    root.mkdir()
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
               XDG_CONFIG_HOME=str(folder / "config"), XDG_DATA_HOME=str(folder / "data"),
               RA2_CONFIG_READONLY="1")
    for key in ("RA2_TEST_TRIAL_STORE", "RA2_TEST_SLOT", "RA2_TEST_REPLAY_EXIT", "RA2_TEST_TRAIN"):
        env.pop(key, None)

    def run(*args, status=0, **options):
        result = subprocess.run([game, "--game-dir", root, "--mission-test", *args], cwd=folder,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=dict(env, **options),
                                text=True, errors="replace", timeout=120)
        log = result.stdout
        if result.returncode != status or any(s in log for s in ("Sanitizer", "runtime error:", "Traceback")):
            raise AssertionError((args, result.returncode, log[-1400:]))
        return log

    path = root / "训练场.map"
    training = TRAINING

    parser_checks(folder)
    play = ("--scenario", path.name, "--self-test")
    # Activate an eight-second timer two seconds into play. Leave time for
    # the defeat animation to finish before the success event can fire.
    # Without action 54 the second trigger ends the mission at five seconds.
    timed = training.replace("32,0,Watch", "47,0,2").replace("21,0,Walker", "13,0,8")
    path.write_text(timed, encoding="utf-8")
    log = run(*play)
    won = re.search(r"scenario MISSION COMPLETE at frame (\d+), flags 1 1", log)
    assert won and int(won[1]) >= 10 * 15, log[-1200:]
    path.write_text(timed.replace("54,2,00000002", "54,2,00000004"), encoding="utf-8")
    log = run(*play)
    assert re.search(r"scenario MISSION FAILED at frame \d+, flags 1 0", log), log[-1200:]
    path.write_text(timed.replace("53,2,00000003", "53,2,00000013"), encoding="utf-8")
    assert "trigger target" in run(*play, status=2)

    # Build with the actual keyboard commands. Keep the Watch but vary its
    # type ID by omitting Navy in missions that need land for the factories.
    for event, product, factory in ((21, "Walker", ""), (19, "Power", ""),
                                    (20, "Probe", "Works,256,19,17"), (22, "Kite", "Pad,256,16,15")):
        mission = training.replace("21,0,Walker", f"{event},0,{product}")
        if factory:
            mission = mission.replace("Navy=yes", "Navy=no").replace(
                "[Houses]", f"3=Home,{factory},0,None,0,0,1,0,0,None,None,None,0,0\n[Houses]")
        path.write_text(mission, encoding="utf-8")
        log = run(*play, "--language", "zh", RA2_TEST_TRAIN=product)
        match = re.search(r"scenario MISSION COMPLETE at frame (\d+), flags 1 1", log)
        assert match and int(match[1]) > 5, (product, log[-1200:])
        print(f"Mission event {event} detected {product} at frame {match[1]}")
    print("Mission trigger enable, disable, relative timer, ownership and production OK")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory(prefix="ra2 staged objectives ") as directory:
        test(args.game.resolve(), Path(directory))
