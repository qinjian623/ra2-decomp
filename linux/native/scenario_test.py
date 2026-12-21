#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Export, edit and play actual maps in independent Linux engine processes."""
from configparser import ConfigParser
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from mission_orders import MissionOrders  # noqa: E402
from trial_score_test import tone  # noqa: E402


def check_routes():
    def script(steps, name="Trail", order="Trail"):
        ini = ConfigParser(interpolation=None)
        ini.optionxform = str
        ini["Waypoints"] = {"2": "20018", "3": "18024", "26": "20018", "99": "25023"}
        ini["Routes"] = {name: steps}
        ini["Reinforcements"] = {"Squad": f"Home,{order},1,Probe"}
        orders = MissionOrders(ini, "MISSION")
        orders.attach(ini)
        assert "Routes" not in ini and "Reinforcements" not in ini
        return [v for k, v in ini[ini["TR000T"]["Script"]].items() if k != "Name"]

    assert script("Move:C,Guard:2,Patrol:D,Attack") == ["3,2", "5,2", "16,3", "0,1"]
    assert script("Move:C,Move:AA,Patrol:CV,Loop:2") == ["3,2", "3,26", "16,99", "6,2"]
    assert script("Guard:1,Loop:1") == ["5,1", "6,1"]
    assert script("Move:C", order="Attack") == ["0,1"]
    assert script("Move:C", order="Guard") == ["5,1"]
    assert len(script(",".join(["Guard:1"] * 50))) == 50
    for steps in ("", "Move", "Move:Z", "Move:C,", "Patrol:CW", "Patrol:01", "Jump:C",
                  "Guard:0", "Guard:-1", "Guard:86401", "Attack:2", "Attack,Move:C",
                  "Loop:1", "Guard:1,Loop:0", "Move:C,Loop:2", "Move:C,Loop:3",
                  "Guard:1,Loop:1,Move:C", "Move:C,Patrol:AA,Loop:1", "Guard:1,Move:C,Loop:2",
                  ",".join(["Guard:1"] * 51)):
        try:
            script(steps)
        except ValueError:
            continue
        raise AssertionError(f"accepted invalid route: {steps}")
    for name, order in (("Guard", "Guard"), ("attack", "attack"), ("Trail", "Missing")):
        try:
            script("Move:C", name, order)
        except ValueError:
            continue
        raise AssertionError((name, order))


def check_patrol(history):
    # The extra red vehicle starts at A. The other scouts are fighting to
    # the south. Read positions from the actual RTTI_UNIT records, in cells.
    visits = []
    for row in history:
        for token in row.split():
            if token.startswith("1.0."):
                _, _, x, y, _, hp, _, limbo = map(int, token.split("."))
                if hp > 0 and not limbo:
                    visits.append((int(row.split(" ", 3)[2]), x // 256, y // 256))

    def near(x, y, after):
        for tick, a, b in visits:
            if tick > after and (a-x)**2 + (b-y)**2 <= 4:
                return tick
        raise AssertionError((x, y, after, visits[::20]))

    start = near(13, 18, 0)
    arrived = near(17, 13, start)
    back = near(13, 18, arrived)
    assert back - arrived >= 2 * 15, (start, arrived, back)
    print(f"scenario: patrol reached A, F, A at frames {start}, {arrived}, {back}")


def add_audio(mission):
    # The two original waves switch to the second song. Between waves a
    # third trigger plays the first song after the frame-35 save point.
    for section, row in (("Triggers", "00000006=TeamA,<none>,Orders,0,1,1,1,0"),
                         ("Tags", "00000016=0,Orders,00000006"),
                         ("Events", "00000006=1,47,0,4"),
                         ("Actions", "00000006=2,21,6,eVa_UnitReady,0,0,0,0,A,20,8,TRIAL01,0,0,0,0,A")):
        mission = mission.replace(f"[{section}]\n", f"[{section}]\n{row}\n")
    mission = mission.replace("00000005=7,11,",
                              "00000005=9,19,7,sIgNaL,0,0,0,0,A,20,8,trial02,0,0,0,0,A,11,")
    return mission.replace("00000003=2,11,", "00000003=3,20,8,TRIAL02,0,0,0,0,A,11,")


def tracks(log):
    return [line.split()[-1] for line in log.splitlines() if line.startswith("ra2: mission score ")]


def test(folder):
    check_routes()
    game = Path(sys.argv[1]).resolve()
    root = folder / "任务 1"
    root.mkdir()
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
               XDG_CONFIG_HOME=str(folder / "config"), XDG_DATA_HOME=str(folder / "data"),
               RA2_CONFIG_READONLY="1")
    for key in ("RA2_TEST_TRIAL_STORE", "RA2_TEST_SLOT", "RA2_TEST_REPLAY_EXIT",
                "RA2_TEST_SCORE", "RA2_TEST_SCORE_ACTION"):
        env.pop(key, None)

    def run(*args, status=0, text=None, **options):
        result = subprocess.run([game, "--game-dir", root, "--mission-test", *args], cwd=folder,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=dict(env, **options),
                                text=True, errors="replace", timeout=130)
        log = result.stdout
        if (result.returncode != status or (text and text not in log) or "Sanitizer" in log or
                "runtime error:" in log or "Traceback" in log):
            raise AssertionError((args, status, result.returncode, text, log[-1200:]))
        return log

    example = root / "试验场 1.map"
    run("--export-scenario", example.name)
    original = example.read_bytes()
    assert b"[Triggers]" in original and b"[IsoMapPack5]" in original
    run("--export-scenario", example.name, status=2)
    assert original == example.read_bytes()
    run("--scenario", "absent.map", "--self-test", status=2, text="not found")
    local = run("--scenario", "--self-test", "--language", "zh", text="scenario MISSION COMPLETE")
    assert "briefing MISSION.MAP [OK]" in local
    assert "在时限内消灭" in local or "Destroy the blue scout" in local
    play = ("--scenario", example.name, "--self-test")
    recording = folder / "过关.rec"
    before = run(*play, "--record-file", recording, text="scenario MISSION COMPLETE")
    assert "flags 0 1" in before
    after = run(*play, "--replay-file", recording, "--language", "zh", text="playback finished")
    steps = [s for s in before.splitlines() if s.startswith("step ")]
    assert len(steps) > 9 and steps == [s for s in after.splitlines() if s.startswith("step ")]
    assert example.read_bytes() == original
    run("--self-test", "--replay-file", recording, status=2, text="requires the original --scenario")
    # Make the timer beat the attack. The two linked triggers set local flag
    # 10 and end the mission, without changing the C++ control script.
    timeout = original.replace(b"1,47,0,90", b"1,47,0,1")
    example.write_bytes(timeout)
    lost = run(*play, text="scenario MISSION FAILED")
    assert "flags 1 0" in lost and "briefing MISSION.MAP [OK]" in lost
    run(*play, "--replay-file", recording, status=2, text="same battlefield")
    assert example.read_bytes() == timeout
    # Check edited text literally (including ampersands and a line break),
    # single-language fallback, a UTF-8 BOM, and maps from older exports.
    plain = timeout[:timeout.index(b"[Briefing]")] + timeout[timeout.index(b"[VariableNames]"):]
    example.write_bytes(plain)
    run(*play, text="briefing MISSION.MAP [OK] Hold the crossing")
    example.write_bytes(b"\xef\xbb\xbf" + plain + "[Briefing]\nChinese=GUI:守卫 A&B\\n保住工厂\n".encode())
    run(*play, "--language", "en", text="briefing MISSION.MAP [OK] GUI:守卫 A&B\n保住工厂")
    for old, new, error in ((b"English=", b"English=" + b"T" * 301, "Briefing/English"),
                            (b"Chinese=", b"Other=", "Briefing/Other"),
                            (b"English=", b"English=" + b"\\n" * 8, "Briefing/English"),
                            (b"English=", b"English=\xff", "invalid scenario INI"),
                            (b"Home,Probe", b"Home,Missing", "Units/0"),
                            (b"1,56,0,10", b"1,56,0,101", "Actions/"),
                            (b"0,Clock,00000003", b"0,Clock,00000008", "Tags/"),
                            (b"Size=0,0,24,20", b"Size=0,0,600,20", "Map"),
                            (b"Name=Hold", b"Name=Other\nName=Hold", "invalid scenario INI")):
        assert old in original
        example.write_bytes(original.replace(old, new))
        run(*play, status=2, text=error)
    assert set(root.iterdir()) == {example}
    # Add one patrol to the outpost example without altering the source map.
    sample = Path(__file__).resolve().parents[1] / "examples" / "outpost.map"
    content = sample.read_text(encoding="utf-8")
    content = content.replace("[Waypoints]\n", "[Waypoints]\n5=13017\n")
    content = content.replace("00000005=6,11,", "00000005=7,11,")
    content = content.replace("80,1,Raid,0,0,0,0,D", "80,1,Raid,0,0,0,0,D,80,1,Lookout,0,0,0,0,A")
    content += "\nLookout=Home,North,1,Probe\n[Routes]\nNorth=Move:F,Guard:2,Patrol:A,Loop:1\n"
    first_chapter = content
    content = add_audio(content)
    env["RA2_TEST_SCORE_ACTION"] = "1"
    expected_tracks = ["TRIAL02", "TRIAL01", "TRIAL02"]
    # Only the recording loads this separate, single-song local playlist.
    (root / "ThEmEmD.ini").write_bytes(b"[Themes]\r\n1=Bonus\r\n[Bonus]\r\nSound=$Local\r\n")
    (root / "LoCaL.WaV").write_bytes(tone(2, 63))
    example.write_text(content, encoding="utf-8")
    waves = folder / "attack.rec"
    log = run(*play, "--language", "zh", "--record-file", waves, text="scenario MISSION COMPLETE")
    (root / "ThEmEmD.ini").unlink()
    (root / "LoCaL.WaV").unlink()
    assert "ra2: 1 local music tracks" in log and tracks(log) == expected_tracks, log[-1200:]
    assert "4 vehicles, 5 infantry, message [援军已到达。], timer [坚守阵地] 231" in log
    # Equivalent spelling must produce the same mission and replay fingerprint.
    canonical = content.replace("sIgNaL", "Signal").replace("eVa_UnitReady", "EVA_UnitReady").replace(
        "trial02", "TRIAL02")
    example.write_text(canonical, encoding="utf-8")
    replay = run(*play, "--language", "en", "--replay-file", waves, text="playback finished")
    assert "local music tracks" not in replay and tracks(replay) == expected_tracks, replay[-1200:]
    history = [s for s in log.splitlines() if s.startswith("step ")]
    assert len(history) > 250 and history == [s for s in replay.splitlines() if s.startswith("step ")]
    assert " flags 0 1 " in history[-1] and " flags 0 0 " in history[200]
    check_patrol(history)
    # Restoring also restores the active TeamClass and both local task forces.
    saved = run(*play, "--language", "zh", RA2_TEST_TRIAL_STORE="write", RA2_CONFIG_READONLY="0")
    loaded = run(*play, "--language", "en", RA2_TEST_TRIAL_STORE="read")
    assert tracks(saved) == expected_tracks[:2] and tracks(loaded) == ["TRIAL01"], (tracks(saved), tracks(loaded))
    rows = [s for s in saved.splitlines() if s.startswith("disk frame ")]
    assert len(rows) == 35 and rows == [s for s in loaded.splitlines() if s.startswith("disk frame ")]
    for old, new, problem in (("11,4,Arrival", "11,4,Missing", "unknown message"),
                              ("19,7,sIgNaL", "19,7,EVA_UnitReady", "invalid SoundList action"),
                              ("19,7,sIgNaL", "19,0,1", "invalid SoundList action"),
                              ("21,6,eVa_UnitReady", "21,6,NOTICE05.WAV", "invalid DialogList action"),
                              ("21,6,eVa_UnitReady", "21,7,EVA_UnitReady", "invalid DialogList action"),
                              ("20,8,TRIAL01", "20,8,Bonus", "invalid music action"),
                              ("20,8,TRIAL01", "20,0,0", "invalid music action"),
                              ("20,8,TRIAL01,0", "20,8,TRIAL01,1", "Actions/00000006"),
                              ("80,1,Raid", "80,1,Missing", "unknown reinforcement"),
                              ("0,0,0,0,D", "0,0,0,0,Z", "unknown reinforcement waypoint"),
                              ("Home,Guard,3,Walker", "Home,Guard,0,Walker", "invalid reinforcement"),
                              ("Move:F", "Move:Z", "unknown route North step 1 waypoint"),
                              ("Loop:1", "Loop:4", "invalid route North step 4"),
                              ("Timer=Hold the line", "Timer=" + "m" * 40, "timer label too long")):
        assert old in content
        example.write_text(content.replace(old, new), encoding="utf-8")
        run(*play, status=2, text=problem)
    second = root / "next.map"
    example.write_text(first_chapter, encoding="utf-8")
    second.write_text(content.replace("Hold the line", "Second watch"), encoding="utf-8")
    campaign = root / "patrol.campaign"
    campaign.write_text(f"[Missions]\n1={example.name}\n2={second.name}\n", encoding="utf-8")
    result = run("--campaign", campaign.name, "--language", "en", "--self-test", text="CAMPAIGN COMPLETE")
    assert "timer [Hold the line]" in result and "timer [Second watch]" in result
    assert tracks(result) == expected_tracks, tracks(result)
    print(f"scenario: victory, timeout, linked flags, {len(steps)} replay frames, messages and reinforcements OK")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 mission draft ") as folder:
        test(Path(folder))
