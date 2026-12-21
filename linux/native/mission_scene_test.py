#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise one-shot trigger actions, a transferred tower and two camera moves."""
from copy import deepcopy
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from mission_technology import Technology  # noqa: E402
from trial_scenario import check_script, location, parse  # noqa: E402
from trial_terrain_test import make_map, theater  # noqa: E402


def script(ini, rows):
    ini.remove_section("Units")  # The automatic scout attack should not decide these missions.
    for name in ("Triggers", "Tags", "Events", "Actions", "CellTags"):
        ini[name] = {}
    for i, (event, *actions) in enumerate(rows, 1):
        key = f"{i:08}"
        ini["Triggers"][key] = f"TeamA,<none>,Stage{i},0,1,1,1,0"
        ini["Tags"][f"{10 + i:08}"] = f"0,Stage{i},{key}"
        ini["Events"][key] = "1," + event
        ini["Actions"][key] = f"{len(actions)}," + ",".join(actions)
    return ini


def objectives(ini):
    ini["Technology"] = {"Defenses": "yes"}
    ini["Structures"]["1"] = "Home,Watch,256,18,21,0,00000015,0,0,1,0,0,None,None,None,0,0"
    return script(ini, [
        ("47,0,1", "12,2,00000002,0,0,0,0,A"),
        ("47,0,3", "68,0,0,0,0,0,0,A"),
        ("47,0,4", "22,2,00000004,0,0,0,0,A"),
        # Setting both flags after deletion visits the remaining tag list.
        ("47,0,90", "56,0,10,0,0,0,0,A", "28,0,12,0,0,0,0,A"),
        ("47,0,6", "14,0,1,0,0,0,0,A"),
        ("57,0,Watch", "67,0,0,0,0,0,0,A"),
        ("47,0,12", "68,0,0,0,0,0,0,A"),
    ])


def camera(ini):
    ini["Waypoints"] = {"0": "44044", "2": "79045", "3": "45079"}
    return script(ini, [
        ("47,0,2", "112,0,0,0,0,0,0,C"),
        ("47,0,4", "48,0,4,0,0,0,0,D"),
        ("47,0,8", "67,0,0,0,0,0,0,A"),
    ])


def parser_checks(folder, original):
    (folder / "rulesmd.ini").write_text("[BuildingTypes]\n0=Hub\n1=Watch\n", encoding="ascii")
    tech = Technology(folder)
    tech.enabled = {"Defenses"}

    def check(ini, *changes, error=None):
        copy = deepcopy(ini)
        for section, key, value in changes:
            copy[section][key] = value
        try:
            check_script(copy, location, None, tech)
        except ValueError as exc:
            if not error or error not in str(exc):
                raise
        else:
            assert not error, (error, changes)
        return copy

    mission = objectives(parse(original))
    assert check(mission)["Events"]["00000006"] == "1,57,0,1"
    for key, code, reason in (
            ("00000001", "12,2,00000001", "itself"),
            ("00000003", "22,2,00000003", "itself"),
            ("00000001", "12,2,00000012", "trigger target"),
            ("00000003", "22,0,00000004", "trigger target"),
            ("00000004", "22,2,00000003", "nested"),
            ("00000004", "12,2,00000003", "nested"),
            ("00000002", "22,2,00000001", "nested"),
            ("00000006", "12,2,00000002", "duplicate"),
            ("00000006", "22,2,00000004", "duplicate"),
            ("00000006", "67,0,1", "Actions"),
            ("00000002", "68,1,0", "Actions")):
        check(mission, ("Actions", key, f"1,{code},0,0,0,0,A"), error=reason)
    for section, key, value in (("Tags", "00000013", "2,Repeat,00000003"),
                                ("Tags", "00000012", "1,Grouped,00000002"),
                                ("Tags", "00000018", "0,Shared,00000004"),
                                ("CellTags", "20019", "00000011"),
                                ("Structures", "1", mission["Structures"]["1"].replace("00000015", "00000012"))):
        check(mission, (section, key, value), error="one-shot")
    check(mission, ("Events", "00000006", "1,57,0,Probe"), error="BuildingTypes")
    check(mission, ("Events", "00000004", "1,7,0,0"), error="mission event")
    check(mission, ("Events", "00000001", "1,1,0,0"), error="mission event")
    tech.enabled.clear()
    check(mission, error="Technology/Defenses=yes")
    view = camera(parse(original))
    for speed in range(5):
        check(view, ("Actions", "00000002", f"1,48,0,{speed},0,0,0,0,D"))
    for action, error in (("48,0,5,0,0,0,0,C", "speed"), ("112,0,1,0,0,0,0,C", "speed"),
                          ("48,0,1,0,0,0,0,B", "waypoint"), ("112,0,0,0,0,0,0,CW", "waypoint"),
                          ("112,1,0,0,0,0,0,D", "camera"), ("48,0,1,0,0,0,1,C", "camera")):
        check(view, ("Actions", "00000001", "1," + action), error=error)


def test(exe, folder):
    game = folder / "临时关卡"
    game.mkdir()
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
               XDG_CONFIG_HOME=str(folder / "cfg"), XDG_DATA_HOME=str(folder / "data"),
               RA2_CONFIG_READONLY="1")
    for name in ("RA2_TEST_TRIAL_STORE", "RA2_TEST_SLOT", "RA2_TEST_REPLAY_EXIT", "RA2_TEST_TRAIN",
                 "RA2_TEST_MISSION_CAMERA", "RA2_TEST_RESTORE_POWER", "RA2_TEST_ESCORT"):
        env.pop(name, None)

    def run(*args, **options):
        result = subprocess.run([exe, "--game-dir", game, "--mission-test", *args], cwd=folder,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=dict(env, **options),
                                text=True, errors="replace", timeout=120)
        log = result.stdout
        if result.returncode or any(x in log for x in ("Sanitizer", "runtime error:", "Traceback")):
            raise AssertionError((args, result.returncode, log[-1400:]))
        return log

    def write(path, ini):
        with path.open("w", encoding="utf-8") as stream:
            ini.write(stream, space_around_delimiters=False)

    path, record = game / "交接.map", folder / "交接.rec"
    run("--export-scenario", path.name)
    original = path.read_bytes()
    parser_checks(folder, original)
    mission = objectives(parse(original))
    write(path, mission)
    play = ("--scenario", path.name, "--self-test")
    log = run(*play, "--language", "zh", "--record-file", record)
    won = re.search(r"scenario MISSION COMPLETE at frame (\d+), flags 1 1", log)
    assert won and 6 * 15 <= int(won[1]) < 12 * 15, log[-1200:]
    replay = run(*play, "--language", "en", "--replay-file", record)
    steps = [line for line in log.splitlines() if line.startswith("step ")]
    assert "playback finished" in replay and len(steps) > 10, replay[-1200:]
    assert steps == [line for line in replay.splitlines() if line.startswith("step ")]

    # Moving the delete action past second three must leave the loss intact.
    mission["Events"]["00000001"] = "1,47,0,9"
    write(path, mission)
    log = run(*play)
    lost = re.search(r"scenario MISSION FAILED at frame (\d+), flags 0 0", log)
    assert lost and 3 * 15 <= int(lost[1]) < 4 * 15, log[-1200:]

    theater(game)
    river, view = game / "河流.yrm", game / "镜头.map"
    river.write_bytes(make_map("open"))
    run("--export-scenario", view.name, "--battlefield", river.name)
    write(view, camera(parse(view.read_bytes())))
    log = run("--scenario", view.name, "--self-test", RA2_TEST_MISSION_CAMERA="1")
    assert "ra2: mission camera jump and scroll OK" in log and "scenario MISSION COMPLETE" in log, log[-1200:]
    print("ra2: mission building loss, trigger deletion and activation, outcomes, replay and camera OK")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 scenes ") as directory:
        test(Path(sys.argv[1]).resolve(strict=True), Path(directory))
