#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Record actual SDL orders and compare playback in a new trial process."""
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
from zlib import crc32

sys.dont_write_bytecode = True
from base_map_test import eight_starts, four_corners, plateau  # noqa: E402
from scout_map_test import field  # noqa: E402
from trial_record import MAGIC  # noqa: E402


def check(exe, root, *, channel=None, islands=False):
    script = Path(__file__).resolve().with_name("mission_test.py")
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
               SDL_AUDIO_DRIVER="dummy", RA2_CONFIG_READONLY="1", XDG_CONFIG_HOME=str(root / "config"))
    env.pop("RA2_TEST_REPLAY_EXIT", None)
    capture, viewer = root / "record here", root / "watch here"
    capture.mkdir()
    viewer.mkdir()

    def run(folder, *args, error=None, difficulty=None, armies=0):
        command = [sys.executable, script, "--interactive", exe, "--self-test", *args]
        proc = subprocess.run(command, env=env, cwd=folder, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, text=True, timeout=165)
        if (proc.returncode != (2 if error else 0) or (error and error not in proc.stdout)
                or "runtime error:" in proc.stdout or "Sanitizer" in proc.stdout or "Traceback" in proc.stdout):
            raise AssertionError(f"{args} returned {proc.returncode}\n{proc.stdout[-1400:]}")
        if difficulty is not None:
            level = ("easy", "normal", "hard").index(difficulty)
            assert f"ra2: mission difficulty {level} vs " in proc.stdout, proc.stdout[:900]
        if armies:
            # Four average-cost units buy two Probes and two Walkers.
            for seat in range(1, armies + 1):
                assert f"starting seat {seat}, 1 yards, 2 vehicles, 2 infantry," in proc.stdout, proc.stdout[:900]
        return [line for line in proc.stdout.splitlines() if line.startswith("step ")]

    def round_trip(name, *args, board=None):
        target = name + " 1.rec"
        use_field = () if board is None else ("--battlefield", board)
        difficulty = None
        if "--difficulty" in args and "--base-battle" not in args:
            difficulty = args[args.index("--difficulty") + 1]
        players = int(args[args.index("--players") + 1]) if "--players" in args else 2
        units = int(args[args.index("--starting-units") + 1]) if "--starting-units" in args else int("--river" in args)
        armies = players if units == 4 else 0
        recorded = run(capture, "--record-file", target, *use_field, *args, difficulty=difficulty, armies=armies)
        data = (capture / target).read_bytes()
        assert data.startswith(MAGIC)
        info, stream = data[len(MAGIC):].split(b"\n", 1)
        meta = json.loads(info)
        if difficulty is not None:
            assert meta["difficulty"] == difficulty
        assert meta.get("river", False) is ("--river" in args)
        assert meta.get("engineers", False) == ("--engineers" in args or "--river" in args)
        if "--tech-sites" in args or "--river" in args:
            assert meta["tech_sites"] is True
        else:
            assert "tech_sites" not in meta
        assert meta.get("naval_support", False) is ("--naval-support" in args or "--strait" in args)
        assert meta.get("strait", False) is ("--strait" in args)
        assert meta.get("redeploy", False) is ("--redeploy" in args)
        if "--build-off-ally" in args:
            assert meta["build_off_ally"] is True
        else:
            assert "build_off_ally" not in meta
        assert meta.get("destroy_all", False) is ("--destroy-all" in args)
        assert meta.get("crates", False) is ("--crates" in args)
        assert meta.get("engine_sidebar", False) is ("--engine-sidebar" in args)
        if units:
            assert meta["starting_units"] == units
        else:
            assert "starting_units" not in meta
        assert meta.get("players", 2) == players
        if "--ai-levels" in args:
            first = args.index("--ai-levels") + 1
            assert meta["ai_levels"] == list(args[first:first + players - 1])
        else:
            assert "ai_levels" not in meta
        if "--teams" in args:
            first = args.index("--teams") + 1
            assert meta["teams"] == list(map(int, args[first:first + players]))
        else:
            assert "teams" not in meta
        size = args[args.index("--resolution") + 1] if "--resolution" in args else "800x600"
        assert meta.get("resolution", "800x600") == size
        assert meta["game_speed"] == 0
        if meta["kind"] in ("base", "airbase", "skirmish"):
            blue = "blue" in args
            assert meta.get("side", "red") == ("blue" if blue else "red")
            assert all(f" side {int(blue)} " in line for line in recorded)
        assert meta.get("shields", False) is ("--shields" in args)
        assert meta["bytes"] == len(stream) and meta["checksum"] == crc32(stream)
        assert len(recorded) > 35 and int(recorded[-1].split()[-1]) == len(stream)
        if board:
            assert board.name.encode() not in data and board.read_bytes() not in data
        # Copy just the recording. The player generates its own maps and
        # receives no temporary files, saved state, seed or player orders.
        (viewer / target).write_bytes(data)
        if channel:
            use_field = ("--battlefield", channel[1])
        played = run(viewer, "--replay-file", target, *use_field, difficulty=difficulty, armies=armies)
        assert data == (viewer / target).read_bytes()
        assert len(recorded) == len(played)
        for before, after in zip(recorded, played):
            if before != after:
                raise AssertionError(f"{name} replay diverged\n{before}\n{after}")
        print(f"{name}: {len(played)} matching steps with pause, resume and exit", flush=True)
        return target, recorded

    if channel:
        group = ("--players", "4", "--teams", "1", "2", "2", "2") if islands else ()
        _, frames = round_trip("channel", "--base-battle", "--naval-support", "--language", "zh", *group, board=channel[0])
        assert len(frames) == 1700
        return

    river, _ = round_trip("河谷 录像", "--river", "--engine-sidebar")
    river_data = (viewer / river).read_bytes()
    assert b"RIVER.MAP" not in river_data and str(root).encode() not in river_data
    run(viewer, "--replay-file", river, "--battlefield", "other.map", error="supplies its own battlefield")
    invalid = viewer / "坏地图.rec"
    for value in (b'false', b'1', b'"../map"'):
        invalid.write_bytes(river_data.replace(b'"river":true', b'"river":' + value))
        run(viewer, "--replay-file", invalid, error="invalid replay settings")

    scout, frames = round_trip("scout", "--difficulty", "hard")
    run(viewer, "--river", "--replay-file", scout, error="does not use the river")
    scout_frames = frames
    assert len(frames) == 300 and len(set(line.split(" selected ")[1].split(" cash ")[0] for line in frames)) > 1
    assert "flags 1 1" in frames[-1]
    env["RA2_TEST_REPLAY_EXIT"] = "1"
    assert run(viewer, "--replay-file", scout) == frames[:48]
    del env["RA2_TEST_REPLAY_EXIT"]
    env["RA2_TEST_PLANNING"] = "1"
    _, frames = round_trip("route", "--language", "zh")
    assert len(frames) == 215
    del env["RA2_TEST_PLANNING"]
    _, frames = round_trip("skirmish", "--skirmish")
    assert "result 1 0" in frames[-1]
    _, frames = round_trip("blue", "--skirmish", "--side", "blue")
    assert "result 1 0" in frames[-1]
    production, frames = round_trip("production", "--production", "--difficulty", "hard")
    assert "cash 15000" in frames[0] and "cash 14740" in frames[-1]
    _, frames = round_trip("shields", "--production", "--shields")
    assert len(frames) == 560 and "shield 1 0 0 0 0" in frames[345]
    assert all(int(value) > 0 for value in frames[380].split(" shield ")[1].split()[1:5])
    run(viewer, "--shields", error="--shields requires")
    run(viewer, "--production", "--shields", "--replay-file", production, error="replay supplies")
    engineer, frames = round_trip("engineers", "--production", "--engineers")
    assert len(frames) == 1020 and "cash 14280" in frames[-1]
    run(viewer, "--engineers", error="--engineers requires --production")
    run(viewer, "--production", "--engineers", "--replay-file", engineer, error="replay supplies")
    panel, frames = round_trip("sidebar", "--production", "--engine-sidebar")
    assert "cash 14300" in frames[-1]
    run(viewer, "--engine-sidebar", error="--engine-sidebar requires --production")
    run(viewer, "--production", "--engine-sidebar", "--replay-file", panel, error="replay supplies")
    flight, frames = round_trip("flight", "--flight", "--difficulty", "easy")
    assert len(frames) == 500 and "cash 14570" in frames[-1]
    run(viewer, "--flight", "--replay-file", production, error="replay supplies")
    run(viewer, "--production", "--replay-file", flight, error="replay supplies")
    naval, frames = round_trip("naval", "--naval", "--difficulty", "hard")
    assert len(frames) == 1050 and "cash 14580" in frames[-1]
    for kind, limit, credits in (("flight", 500, 14570), ("naval", 1050, 14580)):
        _, rows = round_trip(kind + "-sidebar", "--" + kind, "--engine-sidebar")
        assert len(rows) == limit and f"cash {credits}" in rows[-1]
    run(viewer, "--naval", "--replay-file", production, error="replay supplies")
    run(viewer, "--flight", "--replay-file", naval, error="replay supplies")
    run(viewer, "--base-battle", "--naval", error="cannot be combined")
    fleet, frames = round_trip("fleet", "--base-battle", "--naval-support", "--engine-sidebar")
    assert len(frames) == 480
    run(viewer, "--naval-support", error="--naval-support requires")
    crossing, frames = round_trip("strait", "--base-battle", "--strait", "--side", "blue")
    assert len(frames) == 1700
    run(viewer, "--base-battle", "--strait", "--replay-file", crossing, error="replay supplies")
    run(viewer, "--strait", error="--strait requires")
    for extra in (("--players", "3"), ("--host", "--players", "3"), ("--join", "--computers", "1"),
                  ("--host", "--battlefield", "local.map"), ("--battlefield", "local.map")):
        run(viewer, "--base-battle", "--strait", *extra, error="--strait requires")
    supplies, frames = round_trip("supplies", "--base-battle", "--crates")
    assert len(frames) == 410
    run(viewer, "--crates", error="--crates requires")
    run(viewer, "--base-battle", "--crates", "--replay-file", supplies, error="replay supplies")
    moved, frames = round_trip("move", "--base-battle", "--redeploy", "--destroy-all", "--engine-sidebar")
    assert len(frames) == 230
    for option in ("--redeploy", "--destroy-all"):
        run(viewer, option, error="require --base-battle")
        run(viewer, "--base-battle", option, "--replay-file", moved, error="replay supplies")
    # Alliances may be formed during play. No initial teams are required.
    _, frames = round_trip("guards", "--base-battle", "--players", "8", "--starting-units", "10",
                           "--air-support", "--naval-support", "--engineers", "--engine-sidebar",
                           "--defenses", "--shields")
    assert len(frames) == 510
    ally, _ = round_trip("ally", "--base-battle", "--build-off-ally")
    run(viewer, "--build-off-ally", error="--build-off-ally requires --base-battle")
    run(viewer, "--base-battle", "--build-off-ally", "--replay-file", ally, error="replay supplies")
    run(viewer, "--base-battle", "--naval-support", "--replay-file", fleet, error="replay supplies")
    base, frames = round_trip("base", "--base-battle", "--credits", "5000", "--difficulty", "hard", "--fog")
    assert "selected cash 5000 cash 10000 " in frames[0]
    assert "cash 4740" in frames[-1]
    run(viewer, "--base-battle", "--naval", "--replay-file", base, error="cannot be combined")
    airbase, frames = round_trip("airbase", "--base-battle", "--air-support", "--side", "blue", "--engine-sidebar",
                                 "--credits", "5000", "--difficulty", "hard", "--fog")
    assert len(frames) == 510 and "cash 4570" in frames[-1]
    _, frames = round_trip("capture", "--base-battle", "--engineers", "--air-support", "--side", "blue",
                           "--shields", "--engine-sidebar", "--resolution", "1280x720")
    assert "6.1.9600.9600." in frames[320] and "6.0.9600.9600." in frames[-1]
    run(viewer, "--base-battle", "--air-support", "--replay-file", base, error="replay supplies")
    run(viewer, "--base-battle", "--replay-file", airbase, error="replay supplies")
    run(viewer, "--air-support", error="--air-support requires")
    run(viewer, "--base-battle", "--air-support", "--host", "--record-file", base,
        error="recording already exists")
    board = root / "Two hills.yrm"
    board.write_bytes(plateau())
    external, _ = round_trip("battlefield", "--base-battle", "--side", "blue",
                             "--shroud", "--starts", "2", "1", board=board)

    multi = root / "四角高原 1.yrm"
    multi.write_bytes(four_corners())
    group, _ = round_trip("group", "--base-battle", "--players", "4", "--side", "blue",
                          "--starts", "4", "2", "3", "1", "--starting-units", "4", "--engine-sidebar", board=multi)
    run(viewer, "--starting-units", "0", error="--starting-units requires")
    run(viewer, "--base-battle", "--starting-units", "11", error="invalid choice")
    run(viewer, "--replay-file", group, "--battlefield", multi, "--starting-units", "0", error="replay supplies")
    run(viewer, "--replay-file", group, "--battlefield", multi, "--players", "3", error="replay supplies")
    for missing in (("--base-battle", "--engineers"), ("--base-battle", "--battlefield", multi),
                    ("--production", "--engineers", "--battlefield", multi)):
        run(viewer, "--tech-sites", *missing, error="--tech-sites requires")
    # An external map without any sites is still playable with the option on.
    paired, _ = round_trip("pairs", "--base-battle", "--players", "4", "--engine-sidebar",
                           "--engineers", "--tech-sites",
                           "--teams", "1", "2", "1", "2", "--starts", "4", "2", "3", "1", board=multi)
    run(viewer, "--replay-file", paired, "--battlefield", multi, "--tech-sites", error="replay supplies")
    run(viewer, "--replay-file", paired, "--battlefield", multi, "--teams", "1", "1", "2", "2", error="replay supplies")
    full = root / "八人高原.yrm"
    full.write_bytes(eight_starts())
    round_trip("full", "--base-battle", "--players", "8", "--engine-sidebar",
               "--teams", "1", "2", "3", "4", "1", "2", "3", "4",
               "--ai-levels", "default", "normal", "easy", "hard", "easy", "normal", "hard",
               "--starts", "8", "7", "6", "5", "4", "3", "2", "1", board=full)
    run(viewer, "--ai-levels", "easy", error="--ai-levels requires")
    run(viewer, "--base-battle", "--players", "3", "--ai-levels", "easy", error="--ai-levels needs")
    run(viewer, "--base-battle", "--ai-levels", "expert", error="invalid choice")
    run(viewer, "--base-battle", "--host", "--ai-levels", "easy", error="--ai-levels requires")
    run(viewer, "--replay-file", group, "--battlefield", multi, "--ai-levels", "normal", error="replay supplies")
    run(viewer, "--teams", "1", "1", "2", error="--teams requires")
    run(viewer, "--base-battle", "--players", "3", "--teams", "4", "4", "5", error="invalid choice")
    for teams in (("1", "1", "1"), ("1", "0", "2"), ("1", "1"), ("4", "4", "4"), ("1", "3", "4")):
        run(viewer, "--base-battle", "--players", "3", "--teams", *teams, error="--teams needs")
    run(viewer, "--replay-file", scout, "--resolution", "1280x720", error="replay supplies")
    run(viewer, "--resolution", "640x480", error="invalid choice")
    data = (capture / scout).read_bytes()
    run(capture, "--record-file", scout, error="already exists")
    assert data == (capture / scout).read_bytes()
    for option in (("--host",), ("--join",), ("--seat", "2"), ("--computers", "1"),
                   ("--port", "0"), ("--port", "43317"), ("--host", "--serial", "COM1")):
        run(viewer, "--replay-file", scout, *option, error="playback is offline")
    run(viewer, "--replay-file", scout, "--resume", error="require a new match")
    run(viewer, "--replay-file", scout, "--side", "blue", error="replay supplies")
    run(viewer, "--host", "--base-battle", "--side", "blue", error="--side requires")
    run(viewer, "--production", "--side", "blue", error="--side requires")
    run(viewer, "--replay-file", scout, "--base-battle", error="replay supplies")
    run(viewer, "--replay-file", external, error="original --battlefield")
    other = root / "Wrong.yrm"
    other.write_bytes(field())
    run(viewer, "--replay-file", external, "--battlefield", other, error="same battlefield")
    bad = viewer / "bad.rec"
    bad.write_bytes(MAGIC + b"{}\n")
    run(viewer, "--replay-file", bad, error="invalid replay settings")
    bad.write_bytes(data.replace(b'"kind":"solo"', b'"kind":"solo","side":"blue"'))
    run(viewer, "--replay-file", bad, error="invalid replay settings")
    bad.write_bytes(data.replace(b'"kind":"solo"', b'"kind":"solo","shields":true'))
    run(viewer, "--replay-file", bad, error="invalid replay settings")
    bad.write_bytes(data.replace(b'"kind":"solo"', b'"kind":"solo","engineers":true'))
    run(viewer, "--replay-file", bad, error="invalid replay settings")
    bad.write_bytes(data.replace(b'"kind":"solo"', b'"kind":"solo","engine_sidebar":true'))
    run(viewer, "--replay-file", bad, error="invalid replay settings")
    bad.write_bytes(data.replace(b'"kind":"solo"', b'"kind":"solo","players":4'))
    run(viewer, "--replay-file", bad, error="invalid replay settings")
    bad.write_bytes(data.replace(b'"kind":"solo"', b'"kind":"solo","starting_units":2'))
    run(viewer, "--replay-file", bad, error="invalid replay settings")
    bad.write_bytes(data.replace(b'"kind":"solo"', b'"kind":"solo","build_off_ally":true'))
    run(viewer, "--replay-file", bad, error="invalid replay settings")
    bad.write_bytes((capture / ally).read_bytes().replace(b'"build_off_ally":true', b'"build_off_ally":1'))
    run(viewer, "--replay-file", bad, error="invalid replay settings")
    bad.write_bytes(data.replace(b'"kind":"solo"', b'"kind":"solo","resolution":"8192x8192"'))
    run(viewer, "--replay-file", bad, error="invalid replay settings")
    for speed in (b"true", b"7", b"-1", b"3.0"):
        bad.write_bytes(data.replace(b'"game_speed":0', b'"game_speed":' + speed))
        run(viewer, "--replay-file", bad, error="invalid replay game speed")
    legacy = data.replace(b'"game_speed":0,', b"")
    assert legacy != data
    bad.write_bytes(legacy)
    assert run(viewer, "--replay-file", bad) == scout_frames
    data = legacy
    for lan in (None, {}, [], {"seat": 1}, {"seat": 1, "humans": 1}, {"seat": 1, "humans": 3},
                {"seat": True, "humans": 2}, {"seat": 0, "humans": 2}, {"seat": 3, "humans": 2},
                {"seat": 1, "humans": 2.0}, {"seat": 1, "humans": 2, "host": True}):
        bad.write_bytes(data.replace(b'"kind":"solo"', b'"kind":"solo","lan":' + json.dumps(lan).encode()))
        run(viewer, "--replay-file", bad, error="invalid multiplayer replay seats")
    seats = b'"lan":{"humans":2,"seat":1}'
    for extra in (b'"campaign":"pair"', b'"chapters":[1]'):
        bad.write_bytes(data.replace(b'"kind":"solo"', b'"kind":"solo",' + extra + b',' + seats))
        run(viewer, "--replay-file", bad, error="invalid multiplayer replay seats")
    teamed = (capture / paired).read_bytes().replace(b'"game_speed":0,', b"")
    bad.write_bytes(teamed.replace(b'"tech_sites":true', b'"tech_sites":1'))
    run(viewer, "--replay-file", bad, "--battlefield", multi, error="invalid replay settings")
    bad.write_bytes(teamed.replace(b'"players":4', b'"players":4,"lan":{"humans":2,"seat":3}'))
    run(viewer, "--replay-file", bad, "--battlefield", multi, error="invalid multiplayer replay seats")
    for choices in (b"[1,1]", b"[1,1,1,1]", b"[0,0,0,0]", b"[true,2,1,2]", b"[5,2,1,2]", b"[1,2,3,4]"):
        bad.write_bytes(teamed.replace(b'"teams":[1,2,1,2]', b'"teams":' + choices))
        run(viewer, "--replay-file", bad, "--battlefield", multi, error="invalid replay teams")
    recorded = (capture / group).read_bytes()
    for number in (b"-1", b"11", b"true", b"4.0"):
        bad.write_bytes(recorded.replace(b'"starting_units":4', b'"starting_units":' + number))
        run(viewer, "--replay-file", bad, "--battlefield", multi, error="invalid replay settings")
    for number in (b"1", b"9", b"true"):
        bad.write_bytes(recorded.replace(b'"players":4', b'"players":' + number))
        run(viewer, "--replay-file", bad, "--battlefield", multi, error="invalid replay settings")
    bad.write_bytes(recorded.replace(b'"players":4', b'"players":3'))
    run(viewer, "--replay-file", bad, "--battlefield", multi, error="invalid replay starting positions")
    bad.write_bytes(data[:-1])
    run(viewer, "--replay-file", bad, error="invalid replay length")
    bad.write_bytes(data[:-1] + bytes([data[-1] ^ 1]))
    run(viewer, "--replay-file", bad, error="damaged replay data")
    assert not (viewer / "new.rec").exists()
    print("Existing recordings, invalid inputs and map mismatches handled correctly")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="Linux trial record ") as tmp:
        check(Path(sys.argv[1]).resolve(strict=True), Path(tmp))
