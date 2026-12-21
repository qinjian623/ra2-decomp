#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Skirmish against the engine AI, or two GAME_IPX sessions on the same scout map."""
import os
import re
import subprocess
import sys
import time
from pathlib import Path
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from map_view_test import make_map  # noqa: E402
from mission_test import fixtures, mission, rules, to_ini  # noqa: E402


def multiplayer_fixtures(root, *, preview=True, skirmish=False):
    fixtures(root)
    # Keep the two triggers and terrain. The multiplayer loader assigns the
    # houses and creates each player's base unit at their selected waypoint.
    basic = mission.split("[Units]")[0].replace("MultiplayerOnly=no", "MultiplayerOnly=yes")
    basic = basic.replace("Player=Home\n", "")
    path = root / "mission.map"
    terrain = b"[Map]" + path.read_bytes().split(b"[Map]", 1)[1]
    image = b""
    if preview:
        data = make_map(21, 17)
        image = data[data.index(b"[PREVIEW]"):] + b"\r\n"
    path.write_bytes(to_ini(basic) + image + terrain)

    game = rules.split("[Colors]")[0].replace("[General]\n", "[General]\nBaseUnit=Probe\n")
    if skirmish:
        # Both scouts still retaliate when hit. To fire first the player must
        # give an order, while the computer can search for an enemy itself.
        game = game.replace("[Probe]\n", "[Probe]\nCanPassiveAquire=no\n")
    # Two schemes per entry. The original multiplayer color table assigns
    # indices 3 (red) and 11 (blue) to players 0 and 1 respectively.
    colors = """[Colors]
Grey=0,0,140
Red=0,255,255
Brown=50,100,170
LightGrey=0,0,220
Gold=40,210,230
Blue=160,255,255
DarkRed=10,255,160
"""
    if preview:
        colors += "AlliedLoad=100,100,240\nSovietLoad=120,180,240\n"
    (root / "rulesmd.ini").write_bytes(to_ini(game.replace("Sight=6", "Sight=20") + colors))
    for name in ("sidec01.mix", "sidenc01.mix", "sidec01md.mix"):
        (root / name.replace("01", "02")).write_bytes((root / name).read_bytes())


def compare(logs):
    host, guest = ([s for s in log.splitlines() if s.startswith("frame ")] for log in logs)
    assert len(host) == len(guest) >= 300
    orders = []
    for tick, (a, b) in enumerate(zip(host, guest), 1):
        if a != b:
            raise AssertionError(f"LAN simulation diverged\n{a}\n{b}")
        assert a.startswith(f"frame {tick} crc ")
        for data in re.findall(r"order (\d+) (\d+) (\d+) (-?\d+) (-?\d+)", a):
            orders.append(tuple(map(int, data)))
    assert [(player, command) for player, command, *_ in orders] == [(0, 2), (1, 2), (0, 1), (1, 1)]
    actors = [orders[i][2] for i in (0, 1)]
    assert actors[0] != actors[1]
    for player, command, actor, target, destination in orders:
        assert actor == actors[player]
        if command == 2:
            assert target == -1 and destination != -1
        else:
            assert target == actors[1 - player] and destination == -1
    assert "flags 0 0" in host[0] and "flags 1 1" in host[-1]
    assert host[0].count(" unit ") == host[299].count(" unit ") == 2
    assert host[-1].count(" unit ") == 1
    survivor, hp = re.search(r" unit (\d+) \d+ \d+ -?\d+ (\d+) ", host[-1]).groups()
    assert 0 < int(hp) < 120
    for me, log in enumerate(logs):
        result = "won" if me == int(survivor) else "lost"
        assert f"Finished {len(host)} winner {survivor} local {me} {result}" in log
    print(f"{len(host)} identical GAME_IPX frames, two SDL moves and two attacks, player {survivor} won with {hp} HP")


def pair(exe, root, case, port):
    expected = 2 if case in ("rules", "map") else 0
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
               RA2_CONFIG_READONLY="1", RA2_IPX_LOCAL="", RA2_IPX_PEERS="", RA2_TEST_LAN_END=case)
    paths = [root / (case + "-" + role) for role in ("host", "guest")]
    for path in paths:
        path.mkdir()
        multiplayer_fixtures(path, preview=case != "leave")
    if case == "map":
        f = paths[1] / "mission.map"
        f.write_bytes(f.read_bytes().replace(b"0=18013", b"0=18014"))
    if case == "rules":
        f = paths[1] / "rulesmd.ini"
        f.write_bytes(f.read_bytes().replace(b"Speed=6\r", b"Speed=7\r"))
    # Both processes can print more than a pipe buffer. Use separate files
    # and a single deadline so a failed peer cannot leave one test hanging.
    procs = []
    deadline = time.monotonic() + 55
    try:
        for role, path in zip(("host", "guest"), paths):
            with (path / "log").open("wb") as log:
                proc = subprocess.Popen([exe, f"--lan-{role}-mission", str(port)], cwd=path,
                                        stdout=log, stderr=subprocess.STDOUT, env=env)
                procs.append(proc)
            if role == "host":
                while b"ready\n" not in (path / "log").read_bytes():
                    if proc.poll() is not None or time.monotonic() >= deadline:
                        raise RuntimeError((path / "log").read_text(errors="replace")[-2200:])
                    time.sleep(0.02)
        for proc in procs:
            proc.wait(timeout=max(0, deadline - time.monotonic()))
    finally:
        for proc in procs:
            if proc.poll() is None:
                proc.kill()
            proc.wait()
    logs = [(path / "log").read_text(errors="replace") for path in paths]
    for path, proc, output in zip(paths, procs, logs):
        if proc.returncode != expected or "Sanitizer" in output or "runtime error:" in output:
            raise RuntimeError(f"{path.name} exited with {proc.returncode}\n{output[-2300:]}")
    if expected:
        assert all("LAN mission or rules mismatch" in log and "frame 1 " not in log for log in logs)
    elif case == "leave":
        assert "Peer left" in logs[0] and "Local exit" in logs[1]
    elif case == "timeout":
        assert "Host timed out" in logs[0] and "Guest disconnected" in logs[1]
    else:
        compare(logs)


def skirmish(exe, root):
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy",
               SDL_RENDER_DRIVER="software", RA2_CONFIG_READONLY="1")
    def run(order, expected):
        path = root / order
        path.mkdir()
        multiplayer_fixtures(path, skirmish=True)
        if order == "resume":
            (path / "skirmish.sav").write_bytes((root / "attack" / "skirmish.sav").read_bytes())
        env["RA2_TEST_SKIRMISH_ORDER"] = order
        proc = subprocess.run([exe, "--skirmish-mission"], cwd=path, env=env, timeout=35,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if proc.returncode or expected not in proc.stdout or "Sanitizer" in proc.stdout or "runtime error:" in proc.stdout:
            raise RuntimeError(f"skirmish {order} returned {proc.returncode}\n{proc.stdout[-2300:]}")
        rounds = []
        for line in proc.stdout.splitlines():
            if line.startswith("Round "):
                rounds.append([])
            elif line.startswith("frame "):
                rounds[-1].append(line)
            elif line.startswith("Skirmish "):
                print(line)
        return rounds

    run("idle", "player orders 0, winner 1")
    whole, partial, loaded, restarted = run("attack", "player orders 1, winner 0")
    fresh, = run("resume", "player orders 0, winner 0")
    assert len(whole) > 95 and len(partial) == 95
    assert whole == restarted and whole[:95] == partial, "restarted skirmish diverged"
    assert loaded == fresh == whole[35:], "skirmish diverged after loading"
    print(f"Skirmish restart matches {len(whole)} frames. Both restores match {len(fresh)} frames.")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 engine lan ") as directory:
        if sys.argv[2:] == ["--skirmish"]:
            skirmish(Path(sys.argv[1]).resolve(strict=True), Path(directory))
            sys.exit(0)
        for index, case in enumerate(("match", "leave", "timeout", "map", "rules")):
            pair(Path(sys.argv[1]).resolve(strict=True), Path(directory), case, 41000 + os.getpid() % 17000 + index)
        print("Queue_Exit, lost peer, missing preview, different maps and different rules OK")
