#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Watch network orders offline and compare each player's private view."""
import json
import os
import re
import shutil
from pathlib import Path
import signal
import subprocess
import sys
from tempfile import TemporaryDirectory
import time

from lan_test_port import match_port, wait_for_host

DEFENSES = ("--base-battle", "--defenses")
UNITS = ("--base-battle", "--starting-units", "5")
MIXED_AI = ("--base-battle", "--teams", "1", "1", "2", "2",
            "--difficulty", "easy", "--ai-levels", "default", "hard")


def frames(log):
    return [row for row in log.splitlines() if row.startswith("step ")]


def scores(log):
    return [row for row in log.splitlines() if row.startswith("result ")]


def summary(log):
    return "\n".join(row for row in log.splitlines()
                     if not row.startswith(("step ", "group ", "air ")))[-2200:]


def check_defenses(steps, header):
    assert header.get("defenses") is True and header["kind"] == "base", header
    # Recording::trace writes the engine frame after the playback tick.
    # Each RTTI_BUILDING (6) stores its owner, position in leptons and
    # limbo flag. A completed but unplaced building is still in limbo.
    frames_by_number = {int(row.split(" ", 3)[2]): row for row in steps}
    for frame, deployed in ((400, 1), (450, 2), (510, 3)):
        row = frames_by_number[frame]
        assert row.count(" cash 9640") == 2, row
        sites = [set(), set()]
        for token in row.split():
            if token.startswith("6."):
                _, owner, x, y, _, hp, _, limbo = map(int, token.split("."))
                if not limbo and hp > 0:
                    sites[owner].add((x // 256, y // 256))
        assert all(len(side) == deployed for side in sites), (frame, sites)
        if deployed >= 2:
            assert (20, 18) in sites[0] and (34, 37) in sites[1], (frame, sites)
        if deployed == 3:
            assert (19, 22) in sites[0] and (37, 34) in sites[1], (frame, sites)


def check_units(steps, header):
    count = int(UNITS[-1])
    assert header.get("starting_units") == count and header["kind"] == "base", header
    rows = {int(row.split(" ", 3)[2]): row for row in steps}
    # Recording::trace includes mobile yards in RTTI_UNIT (1). Once deployed,
    # each becomes a building (6), leaving just scouts and infantry (15).
    for frame in (1, 85, 160, 410, 460):
        row = rows[frame]
        forces = [{1: [], 6: [], 15: []} for _ in range(2)]
        for token in row.split():
            if token.count(".") != 7:
                continue
            kind, owner, x, y, _, hp, _, limbo = map(int, token.split("."))
            if owner in (0, 1) and not limbo and hp > 0:
                forces[owner][kind].append((x // 256, y // 256))
        expected = ((count + 1) // 2 + (frame == 1), int(frame != 1), count // 2)
        for army in forces:
            assert tuple(len(army[k]) for k in (1, 6, 15)) == expected, (frame, army)
        if frame in (85, 410):
            selected = row.split(" selected", 1)[1].split(" cash ", 1)[0].split()
            assert len(selected) == count, (frame, selected)
            before = forces
        if frame in (160, 460):
            for first, last in zip(before, forces):
                assert first[1] != last[1] or first[15] != last[15], (frame, first, last)


def match(exe, root, count=2, args=(), only_guest=False, computers=0, *, bundle_env=None, speed=False,
          follow=False, host_rover=False, battlefield=None):
    root.mkdir()
    port = match_port()
    script = Path(__file__).with_name("mission_test.py").resolve()
    if bundle_env is None:
        command = [sys.executable, script, "--interactive", exe, "--self-test"]
    else:
        command = [exe, "--mission-test", "--self-test"]
    if battlefield is not None:
        # Each participant must supply the map, even with shared host settings.
        command += ["--battlefield", battlefield]
    env = dict(os.environ if bundle_env is None else bundle_env, HOME=str(root),
               SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
               SDL_AUDIO_DRIVER="dummy", XDG_DATA_HOME=str(root / "data"),
               XDG_CONFIG_HOME=str(root / "config"), RA2_CONFIG_READONLY="1")
    for name in ("RA2_TEST_LAN_END", "RA2_TEST_REPLAY_EXIT", "RA2_TEST_TRIAL_STORE"):
        env.pop(name, None)
    labels = [f"海风𠀀{i + 1}号" for i in range(count)]
    env["RA2_TEST_LAN_NAMES"] = ",".join(labels)
    if speed:
        env["RA2_TEST_LAN_END"] = "speed"
    if args == DEFENSES:
        env["RA2_TEST_LAN_DEFENSES"] = "1"
    children = []
    if host_rover:
        assert bundle_env is None and not only_guest and count == 2
        from rover_model import write_rover
        models = root / "0" / "本地 侦察车"
    try:
        for i in range(count):
            if follow and i == 1:
                wait_for_host(*children[0][:2])
            folder = root / str(i)
            folder.mkdir()
            file = folder / "联机.rec"
            opts = [*args, "--port", port, "--host" if i == 0 else "--join"]
            if host_rover and i == 0:
                write_rover(models)
                opts += ["--game-dir", models]
            if count + computers > 2:
                opts += ["--players", str(count + computers), "--seat", str(i + 1), "--computers", str(computers)]
            if i and follow:
                opts = ["--join", "--use-host-rules", "--port", port, "--seat", str(i + 1)]
                if "--river" in args:
                    opts.append("--river")
            if i and "--base-battle" in args:
                opts += ["--engine-sidebar"]
            opts.append("--player-name=" + labels[i])
            if i or not only_guest:
                opts += ["--record-file", file]
            log = folder / "live"
            with log.open("wb") as stream:
                proc = subprocess.Popen([*command, *opts, "--language", "zh"], cwd=folder,
                    stdout=stream, stderr=subprocess.STDOUT, env=env, start_new_session=True)
            children.append((proc, log, file))
        deadline = time.monotonic() + 230
        while time.monotonic() < deadline:
            status = [p.poll() for p, _, _ in children]
            if all(n is not None for n in status) or any(n not in (None, 0) for n in status):
                break
            time.sleep(.1)
        assert all(p.poll() == 0 for p, _, _ in children), [
            (p.poll(), summary(log.read_text(errors="replace"))) for p, log, _ in children]
    finally:
        for proc, _, _ in children:
            if proc.poll() is None:
                try:
                    os.killpg(proc.pid, signal.SIGTERM)
                    proc.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    os.killpg(proc.pid, signal.SIGKILL)
                    proc.wait()
                except ProcessLookupError:
                    proc.wait()
    if host_rover:
        # Neither offline player can access the original VXL, HVA or INI.
        shutil.rmtree(models)
    for seat, (_, log, file) in enumerate(children, 1):
        if only_guest and seat == 1:
            assert not file.exists()
            continue
        live = log.read_text(errors="replace")
        trace = frames(live)
        contents = file.read_bytes()
        assert len(trace) > 100, summary(live)
        if host_rover:
            assert b"ROVER" not in contents.upper() and b"TRIALART.INI" not in contents.upper()
            if seat == 1:
                draws = re.findall(r"^ra2: Probe model ROVER, turret 1, barrel 1, draws (\d+)$", live, re.M)
                assert len(draws) == 1 and int(draws[0]) > 0, summary(live)
                print(f"ra2: host drew the local rover {draws[0]} times", flush=True)
            else:
                assert "Probe model " not in live, summary(live)
        if speed:
            assert "host speed changes 15 12 15 20 OK" in live, summary(live)
            assert [int(trace[i].split(" speed ")[-1].split()[0]) for i in (60, 97, 132, 194)] == [0, 5, 4, 3]
        header = json.loads(contents.split(b"\n", 2)[1])
        assert header["lan"] == {"humans": count, "seat": seat}, header
        if "--strait" in args:
            assert header.get("strait") is True and header.get("naval_support") is True, header
            assert header["starts"] is None and "players" not in header and count == 2
            assert {line.split()[2] for line in live.splitlines() if line.startswith("boat ")} == {"0", "1"}
        if follow and seat > 1:
            assert "ra2: received host settings" in live and header["engine_sidebar"]
            host = json.loads(children[0][2].read_bytes().split(b"\n", 2)[1])
            for key in ("kind", "credits", "sight", "starting_units", "players", "teams", "difficulty", "ai_levels",
                        "shields", "naval_support", "strait", "redeploy", "defenses", "crates", "build_off_ally",
                        "destroy_all", "engineers", "tech_sites", "river", "starts"):
                assert header.get(key) == host.get(key), (key, host, header)
        assert int(trace[-1].split()[-1]) == header["bytes"]
        assert str(root).encode() not in contents and b"127.0.0." not in contents
        assert "ra2: live LAN names in seat order OK" in live, summary(live)
        for message in ("桥头集合", "部队集结", "红队准备", *labels):
            assert message.encode("utf-16le") not in contents and message.encode() not in contents
        # There are no peers or port settings left in this process.
        output = file.parent / "play"
        with output.open("wb") as stream:
            result = subprocess.run([*command, "--replay-file", file, "--language", "en"],
                        cwd=root, env=env, stdout=stream, stderr=subprocess.STDOUT, timeout=200)
        played = output.read_text(errors="replace")
        assert result.returncode == 0 and "playback finished" in played, (seat, result.returncode, summary(played))
        assert "live LAN names" not in played and not any(name in played for name in labels)
        if host_rover:
            assert "Probe model " not in played, (seat, summary(played))
        if "--river" in args:
            assert header["river"] and header["tech_sites"] and header["engineers"]
            assert header["starts"] == [1, 2] and b"RIVER.MAP" not in contents
            assert "2 bridge repair huts" in live and "2 bridge repair huts" in played
        if "--tech-sites" in args:
            assert header["tech_sites"] and header["engineers"] and header["starts"] == [2, 1]
            assert "3 neutral tech sites" in live and "3 neutral tech sites" in played
            assert battlefield.name.encode() not in contents
        if args == MIXED_AI:
            assert header["difficulty"] == "easy" and header["ai_levels"] == ["default", "hard"]
            for log_text in (live, played):
                for slot, factors in ((3, "level 2, firepower 0.85, build time 1.20"),
                                      (4, "level 0, firepower 1.10, build time 0.90")):
                    assert f"starting AI seat {slot}, {factors}, credits 20000" in log_text, summary(log_text)
        steps = frames(played)
        assert len(trace) == len(steps), (seat, len(trace), len(steps))
        for tick, (a, b) in enumerate(zip(trace, steps)):
            assert a == b, (seat, tick, a[:700], b[:700])
        if args == DEFENSES:
            check_defenses(steps, header)
        if args == UNITS:
            check_units(steps, header)
        assert scores(live) == scores(played), (seat, scores(live), scores(played))
        assert len(scores(played)) == (0 if "host surrendered" in live else count + computers)
        if args == UNITS and bundle_env is None:
            from replay_camera_test import compare
            view = subprocess.run([*command, "--replay-file", file, "--language", "zh"], cwd=root,
                                  env=dict(env, RA2_TEST_REPLAY_VIEW="1"), text=True,
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=200)
            assert not view.returncode and "playback finished" in view.stdout, (seat, summary(view.stdout))
            compare(trace, frames(view.stdout))
            assert scores(view.stdout) == scores(live)
        assert file.read_bytes() == contents
        print(f"ra2: {root.name}, seat {seat}, {len(steps)} live and replay ticks agree", flush=True)


if __name__ == "__main__":
    with TemporaryDirectory(prefix="LAN replay ") as work:
        exe = Path(sys.argv[1]).resolve()
        root = Path(work)
        if sys.argv[2:] == ["river"]:
            match(exe, root / "river", args=("--base-battle", "--river"), follow=True)
            sys.exit(0)
        if sys.argv[2:] == ["sites"]:
            from trial_sites_test import field, theater
            theater(root, art=True)
            board = root / "港湾 物资.yrm"
            board.write_bytes(field())
            match(exe, root / "sites", follow=True, battlefield=board,
                  args=("--base-battle", "--engineers", "--tech-sites", "--starting-units", "5", "--starts", "2", "1"))
            sys.exit(0)
        if sys.argv[2:] == ["ai-levels"]:
            match(exe, root / "co-op", args=MIXED_AI, computers=2, follow=True)
            sys.exit(0)
        if sys.argv[2:] == ["defenses"]:
            match(exe, root / "defenses", args=DEFENSES)
            sys.exit(0)
        if sys.argv[2:] == ["units"]:
            match(exe, root / "units", args=UNITS)
            sys.exit(0)
        match(exe, root / "scouts", speed=True, host_rover=True)
        match(exe, root / "relocate", args=("--base-battle", "--redeploy", "--destroy-all"))
        match(exe, root / "supplies", args=("--base-battle", "--crates"))
        match(exe, root / "bases", args=("--base-battle",), only_guest=True)
        match(exe, root / "co-op", args=MIXED_AI, computers=2, follow=True)
        match(exe, root / "allies", 3, ("--base-battle", "--teams", "0", "1", "1", "--fog"))
        # The first seat exits at tick 320. The remaining seats continue
        # without turning the eliminated player into an AI during playback.
        match(exe, root / "departure", 4, ("--base-battle", "--teams", "1", "2", "1", "2"))
