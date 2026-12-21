#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Play two editable missions on a real engine field with water, ramps and ore."""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile

sys.dont_write_bytecode = True
from bootstrap_test import archive  # noqa: E402
from trial_terrain_test import make_map, theater  # noqa: E402
from trial_scenario import parse  # noqa: E402


def technology(run, game, folder):
    examples = Path(__file__).resolve().parents[1] / "examples"
    harbour = game / "守住港口.map"
    data = (examples / "harbour.map").read_bytes()
    harbour.write_bytes(data)
    play = ("--self-test", "--scenario", harbour.name)
    recording = folder / "守港.rec"
    recorded = run(*play, "--record-file", recording, "--language", "zh", text="scenario MISSION COMPLETE")
    assert "mission forces, 5 vehicles, 1 infantry, 1 aircraft, 4 structures, shields 1" in recorded
    assert "mission animations SWELL ARCFLASH" in recorded
    replay = run(*play, "--replay-file", recording, "--language", "en", text="playback finished")
    assert len(frames(recorded)) > 200 and frames(recorded) == frames(replay)
    saved = run(*play, RA2_TEST_TRIAL_STORE="write", RA2_CONFIG_READONLY="0", text="disk test write OK")
    read = run(*play, "--language", "zh", RA2_TEST_TRIAL_STORE="read", text="disk test read OK")
    def ticks(log):
        return [line for line in log.splitlines() if line.startswith("disk frame ")]
    assert len(ticks(saved)) > 30 and ticks(read) == ticks(saved)

    # Technology from the opening map remains available after Read_Scenario
    # replaces the first chapter, even if the next one has no extra units.
    other = game / "第二关.map"
    run("--export-scenario", other.name)
    manifest = game / "港口.campaign"
    manifest.write_text(f"[Missions]\n1={harbour.name}\n2={other.name}\n", encoding="utf-8")
    result = run("--self-test", "--campaign", manifest.name, text="scenario CAMPAIGN COMPLETE")
    assert result.count("mission forces,") == 2 and "campaign 2 PART02.MAP" in result
    assert result.count("mission animations SWELL ARCFLASH") == 2
    assert harbour.read_bytes() == data
    with other.open("ab") as stream:
        stream.write(b"\n[Technology]\nNavy=no\n")
    run("--self-test", "--campaign", manifest.name, error="same Technology settings")
    for old, new, why in ((b"Aircraft=yes", b"Aircraft=maybe", "Technology/Aircraft"),
                          (b"Aircraft=yes", b"Aircraft=no", "Technology/Aircraft=yes"),
                          (b"Engineers=yes", b"Engineers=no", "Technology/Engineers=yes"),
                          (b"Navy=yes", b"Navy=no", "Technology/Navy=yes"),
                          (b"Dock,256,22,13", b"Dock,256,20,15", "needs 3x3 water"),
                          (b"Launch,256,21,16", b"Launch,256,19,20", "needs 1x1 water"),
                          (b"Probe,256,19,20", b"Probe,256,24,18", "needs land")):
        assert old in data
        harbour.write_bytes(data.replace(old, new))
        run(*play, error=why)
    print(f"Harbour mission, {len(frames(recorded))} recorded frames, disk save and next chapter OK")


def frames(log):
    return [s for s in log.splitlines() if s.startswith("step ")]


def campaign_fields(run, game, folder):
    from trial_civilian_test import scenery, town
    from re import findall

    scenery(game, classic=False)
    theater(game, art=True)
    river = game / "水道.yrm"
    river.write_bytes(make_map("open"))
    village = game / "桥梁.yro"
    village.write_bytes(archive({"TOWN.MAP": town()}))
    for name, source, pos in (("水道.map", river.name, "1"), ("桥头.map", village.name + ":TOWN.MAP", "2")):
        run("--export-scenario", name, "--battlefield", source, "--starts", pos)
    run("--export-scenario", "平地.map")
    manifest = game / "过境.campaign"

    def stages(*levels):
        manifest.write_text("[Missions]\n" + "".join(f"{i}={p}\n" for i, p in enumerate(levels, 1)),
                            encoding="utf-8")

    play = "--self-test", "--campaign", manifest.name
    stages("平地.map", "水道.map", "桥头.map", "平地.map")
    recording = folder / "四关.rec"
    recorded = run(*play, "--language", "zh", "--record-file", recording, text="scenario CAMPAIGN COMPLETE")
    replay = run(*play, "--language", "en", "--replay-file", recording, text="playback finished")
    assert recorded.count("ra2: recorded ") == replay.count("ra2: playback finished") == 4
    for log in (recorded, replay):
        assert findall(r"chapter (\d+) drew [1-9]\d* local terrain tiles", log) == ["2", "3"]
        assert "3 trees and 2 shelters" in log and "8 high bridge spans" in log
        assert findall(r"chapter (\d+) drew \d+ local trees and \d+ local shelters", log) == ["3"]
    assert frames(recorded) == frames(replay) and len(frames(recorded)) > 100
    saved = "campaign 2 PART02.MAP, frame 4, relay 1"
    run(*play, RA2_TEST_TRIAL_STORE="campaign", RA2_CONFIG_READONLY="0", text="scenario CAMPAIGN COMPLETE")
    run(*play, RA2_TEST_TRIAL_STORE="chapter", text=saved)
    listing = run("--list-saves", text=manifest.name)
    key = listing.splitlines()[0].split("\t")[-1]
    run("--self-test", "--load-save", key, text=saved)
    river.write_bytes(make_map("rock"))
    run(*play, "--replay-file", recording, error="same battlefield")
    river.write_bytes(make_map("open"))

    # Start externally, return to the trial's lake, then visit the town
    # twice. Do not duplicate terrain rules or keep drawing the last coast.
    harbour = game / "港口.map"
    harbour.write_bytes((Path(__file__).resolve().parents[1] / "examples/harbour.map").read_bytes())
    with (game / "水道.map").open("ab") as stream:
        stream.write(b"\n[Technology]\nNavy=yes\nEngineers=yes\nAircraft=yes\nShields=yes\n")
    stages("水道.map", harbour.name, "桥头.map", "桥头.map")
    end = run(*play, text="scenario CAMPAIGN COMPLETE")
    assert end.count("mission animations SWELL ARCFLASH") == 4
    assert findall(r"chapter (\d+) drew \d+ local trees and \d+ local shelters", end) == ["3", "4"]
    assert findall(r"chapter (\d+) drew [1-9]\d* local terrain tiles", end) == ["1", "3", "4"]
    print(f"Campaign changes maps, {len(frames(recorded))} replay frames, saved chapter and naval mission OK")


def test(exe, folder):
    game = folder / "自制地图"
    game.mkdir()
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
               XDG_DATA_HOME=str(folder / "data"), XDG_CONFIG_HOME=str(folder / "config"), RA2_CONFIG_READONLY="1")
    for key in ("RA2_TEST_TRIAL_STORE", "RA2_TEST_SLOT", "RA2_TEST_REPLAY_EXIT"):
        env.pop(key, None)

    def run(*args, text=None, error=None, **overrides):
        result = subprocess.run([exe, "--game-dir", game, "--mission-test", *args],
                                cwd=folder, env=dict(env, **overrides), stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True, timeout=70)
        output = result.stdout
        if (result.returncode != (2 if error else 0) or (text and text not in output) or
                (error and error not in output) or any(t in output for t in ("Sanitizer", "runtime error:", "Traceback"))):
            tail = "\n".join(line for line in output.splitlines() if not line.startswith("step "))
            raise AssertionError(f"{args} returned {result.returncode}\n{tail[-1400:]}")
        return output

    if sys.argv[2:] == ["--campaign-fields"]:
        return campaign_fields(run, game, folder)
    if sys.argv[2:] == ["--technology"]:
        return technology(run, game, folder)
    theater(game, art=True)
    river = game / "河流 1.yrm"
    original = make_map("open")
    river.write_bytes(original)
    one, two = game / "上游.map", game / "下游.map"
    for n, path in enumerate((one, two), 1):
        run("--export-scenario", path.name, "--battlefield", river.name, "--starts", str(n), text="base at")
        script = parse(path.read_bytes())
        assert script["Battlefield"]["File"] == river.name and "IsoMapPack5" not in script
        assert (int(script["Waypoints"]["0"]) > 60000) == (n == 2)
        assert str(game) not in path.read_text()
    assert river.read_bytes() == original
    script = one.read_bytes()
    recording = folder / "第一局.rec"
    play = ("--self-test", "--scenario", one.name)
    run(*play, text="scenario MISSION COMPLETE")
    recorded = run(*play, "--language", "zh", "--record-file", recording, text="scenario MISSION COMPLETE")
    replay = run(*play, "--language", "en", "--replay-file", recording, text="playback finished")
    assert len(frames(recorded)) > 10 and frames(recorded) == frames(replay)
    run(*play, RA2_TEST_TRIAL_STORE="write", RA2_CONFIG_READONLY="0", text="disk test write OK")
    run(*play, RA2_TEST_TRIAL_STORE="read", text="disk test read OK")
    listing = run("--list-saves", text=one.name)
    saved = listing.splitlines()[0].split("\t")[-1]
    run("--self-test", "--load-save", saved, text="resumed save at frame 35")
    campaign = game / "两岸.campaign"
    campaign.write_text(f"[Missions]\n1={one.name}\n2={two.name}\n", encoding="utf-8")
    result = run("--campaign", campaign.name, "--self-test", text="scenario CAMPAIGN COMPLETE")
    assert "campaign 2 PART02.MAP" in result
    # The external map supplies a six-cell-wide river, with a land
    # crossing in the middle. Building on that crossing must be refused.
    coastal = script.replace(b"[Houses]", b"1=Home,Dock,256,56,48,0,None,0,0,1,0,0,None,None,None,0,0\n[Houses]")
    coastal = coastal.replace(b"[Structures]", b"2=Home,Launch,256,60,49,128,Guard,None,0,-1,0,-1,1,0,0\n[Structures]")
    coastal += b"\n[Technology]\nNavy=yes\n"
    one.write_bytes(coastal)
    run(*play, text="mission forces, 3 vehicles, 0 infantry, 0 aircraft, 2 structures")
    one.write_bytes(coastal.replace(b"Dock,256,56,48", b"Dock,256,56,53"))
    run(*play, error="needs 3x3 water")
    one.write_bytes(script.replace(b"1,47,0,90", b"1,47,0,1"))
    run(*play, text="scenario MISSION FAILED")
    one.write_bytes(script.replace(b"[VariableNames]", b"[CellTags]\n1001=00000011\n[VariableNames]"))
    run(*play, error="outside playable area")
    one.write_bytes(script.replace(river.name.encode(), b"../river.map"))
    run(*play, error="Battlefield/File")
    one.write_bytes(script)
    absent = game / "invalid.map"
    run("--export-scenario", absent.name, "--battlefield", river.name, "--starts", "9", error="starting point")
    assert not absent.exists()
    river.write_bytes(make_map("rock"))
    run(*play, "--replay-file", recording, error="same battlefield")
    river.unlink()
    run(*play, error="map")
    pack = game / "包.yro"
    pack.write_bytes(archive({"RIVER.MAP": original}))
    run("--export-scenario", absent.name, "--battlefield", pack.name + ":RIVER.MAP")
    run("--self-test", "--scenario", absent.name, text="scenario MISSION COMPLETE")
    # The ZIP may use subdirectories, but [Battlefield] always stores leaf
    # names relative to the exported mission. Test both default selections.
    bundle = game / "河流 合集.ZIP"
    reversed_starts = original.replace(b"Waypoint1=44,44\nWaypoint2=80,80", b"Waypoint1=80,80\nWaypoint2=44,44")
    reversed_starts = reversed_starts.replace(b"0=44044\n1=80080", b"0=80080\n1=44044")
    maps = archive({"FLOW.PKT": b"[MultiMaps]\r\n1=River\r\n",
                    "RIVER.MAP": reversed_starts, "FERRY.MPR": original})
    with ZipFile(bundle, "w", compression=ZIP_DEFLATED) as archive_zip:
        archive_zip.writestr("地图/河流 1.yrm", original)
        archive_zip.writestr("扩展/Flow.yro", maps)
    for i, member in enumerate(("", ":河流 1.yrm", ":Flow.yro", ":Flow.yro:FERRY.MPR")):
        mission = game / f"河口 {i}.map"
        reference = bundle.name + member
        run("--export-scenario", mission.name, "--battlefield", reference, text="base at")
        draft = parse(mission.read_bytes())
        assert draft["Battlefield"]["File"] == reference
        assert (int(draft["Waypoints"]["0"]) > 60000) == (member == ":Flow.yro")
    # The typed YRO member must recreate the original standalone field exactly.
    replay = run("--self-test", "--scenario", mission.name, "--replay-file", recording, text="playback finished")
    assert frames(replay) == frames(recorded)
    mission.write_bytes(script.replace(river.name.encode(), (bundle.name + ":扩展/Flow.yro:FERRY.MPR").encode()))
    run("--self-test", "--scenario", mission.name, error="Battlefield/File")
    print(f"Custom terrain, two starts, campaign, disk save, {len(frames(recorded))} replay frames and map package OK")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="Linux mission field ") as tmp:
        test(Path(sys.argv[1]).resolve(strict=True), Path(tmp))
