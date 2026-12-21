#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Use two identical scouts to distinguish a tagged delivery from a visit."""
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from mission_orders import MissionOrders  # noqa: E402
from trial_scenario import TERRAIN, parse, validate  # noqa: E402

EXAMPLE = Path(__file__).resolve().parents[1] / "examples" / "escort.map"


def check_entries(data):
    def check(text):
        ini = parse(text.encode())
        validate(ini, parse(data), orders=MissionOrders(ini, "MISSION"))

    text = data.decode()
    check(text)
    check(text.replace("34,0,2", "34,0,99").replace("2=23023", "99=23023").replace("17,0,2,", "17,0,99,"))
    for old, new, error in (
            ("34,0,2", "34,0,4", "waypoint"),
            ("34,0,2", "34,0,100", "Events/"),
            ("34,0,2", "34,0,C", "Events/"),
            ("34,0,2", "34,1,2", "Events/"),
            ("2=23023", "2=510510", "Waypoints/2"),
            ("Guard,00000011", "Guard,None", "moving unit"),
            ("Guard,00000011", "Guard,000000AB", "Units/1 tag")):
        assert old in text
        try:
            check(text.replace(old, new))
        except ValueError as exc:
            assert error in str(exc), exc
        else:
            raise AssertionError((old, new))


def steps(log):
    return [line for line in log.splitlines() if line.startswith("step ")]


def scouts(row):
    positions = []
    for obj in row.split():
        if obj.startswith("1.0."):  # RTTI_UNIT, Home
            _, _, x, y, _, hp, _, limbo = map(int, obj.split("."))
            if hp > 0 and not limbo:
                positions.append((x // 256, y // 256))
    assert len(positions) == 2, row
    return positions


def campaign(run, root, data):
    from trial_terrain_test import make_map, theater

    # Move the same vehicle pair and goals onto grass west of the river.
    # The second chapter must read its own waypoints and tag instances.
    theater(root, art=True)
    (root / "河谷.yrm").write_bytes(make_map("open"))
    external = parse(data)
    for section in (*TERRAIN, "Header"):
        external.remove_section(section)
    external["Battlefield"] = {"File": "河谷.yrm"}
    for key, point in external["Waypoints"].items():
        external["Waypoints"][key] = str(int(point) + 26 * 1001)
    for key, row in external["Units"].items():
        fields = row.split(",")
        fields[3:5] = [str(int(n) + 26) for n in fields[3:5]]
        external["Units"][key] = ",".join(fields)
    with (root / "第二关.map").open("w", encoding="utf-8") as stream:
        external.write(stream, space_around_delimiters=False)
    # Global flags persist across missions. Reserve flag 12 for the second
    # delivery so the frame-130 check can distinguish the two chapters.
    (root / "第一关.map").write_bytes(data.replace(b"28,0,12,", b"28,0,13,"))
    manifest = root / "两封信.campaign"
    manifest.write_text("[Missions]\n1=第一关.map\n2=第二关.map\n", encoding="utf-8")
    log = run("--campaign", manifest.name, "--language", "en", mode="1")
    assert "scenario CAMPAIGN COMPLETE" in log and "campaign 2 PART02.MAP" in log, log[-1400:]
    assert log.count("timer [Delivery]") == 2, log[-1400:]
    print("Escort completed on built-in terrain and on an external campaign battlefield")


def check(game, folder, mixed):
    root = folder / "送信"
    root.mkdir()
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
               XDG_CONFIG_HOME=str(folder / "config"), XDG_DATA_HOME=str(folder / "data"),
               RA2_CONFIG_READONLY="1")
    for name in ("RA2_TEST_TRIAL_STORE", "RA2_TEST_SLOT", "RA2_TEST_REPLAY_EXIT", "RA2_TEST_TRAIN",
                 "RA2_TEST_RESTORE_POWER", "RA2_TEST_ESCORT"):
        env.pop(name, None)

    def run(*args, mode=None):
        child = dict(env, RA2_TEST_ESCORT=mode) if mode else env
        result = subprocess.run([game, "--game-dir", root, "--mission-test", "--self-test", *args],
                                cwd=folder, env=child, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True, errors="replace", timeout=100)
        log = result.stdout
        if result.returncode or any(s in log for s in ("Sanitizer", "runtime error:", "Traceback")):
            raise AssertionError((args, result.returncode, log[-1800:]))
        return log

    data = EXAMPLE.read_bytes()
    check_entries(data)
    if mixed:
        campaign(run, root, data)
        return
    mission = root / "护送.map"
    mission.write_bytes(data)
    play = ("--scenario", mission.name)
    recording = folder / "送达.rec"
    live = run(*play, "--record-file", recording, "--language", "zh", mode="1")
    won = re.search(r"scenario MISSION COMPLETE at frame (\d+), flags 1 1", live)
    assert won and int(won[1]) > 134, live[-1400:]
    assert "timer [送达时限]" in live, live[:1400]
    rows = {int(row.split(" ", 3)[2]): row for row in steps(live)}
    assert " flags 0 0 " in rows[5] and " flags 1 0 " in rows[130]
    assert " flags 1 1 " in rows[max(rows)]
    assert set(scouts(rows[5])) == {(18, 18), (15, 21)}
    escort, courier = scouts(rows[130])
    assert courier == (15, 21) and max(abs(c-23) for c in escort) <= 5, (escort, courier)
    replay = run(*play, "--replay-file", recording, "--language", "en")
    assert "playback finished" in replay and steps(live) == steps(replay), replay[-1000:]

    # The same escort arrives, but this time nobody sends the courier.
    mission.write_bytes(data.replace(b"27,0,90,", b"27,0,10,"))
    lost = run(*play, "--language", "en", mode="timeout")
    failed = re.search(r"scenario MISSION FAILED at frame (\d+), flags 1 0", lost)
    assert failed and int(failed[1]) >= 150, lost[-1400:]
    print(f"Escort arrived first, courier won at frame {won[1]}, escort alone lost at {failed[1]}")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 escort ") as path:
        check(Path(sys.argv[1]).resolve(strict=True), Path(path), sys.argv[2:] == ["campaign"])
