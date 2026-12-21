#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Play from the LAN page and verify both windows return to the same settings."""
import os
from pathlib import Path
import re
import signal
import subprocess
import sys
from tempfile import TemporaryDirectory
import time

sys.dont_write_bytecode = True
from lan_test_port import match_port  # noqa: E402
from lan_view_test import check_bases, check_fleet  # noqa: E402
from scout_map_test import field  # noqa: E402
from lan_group_map_test import field as group_field  # noqa: E402


def check_group_shields(logs, frames, replay):
    # Each peer reports all three yards in house order, irrespective of its own seat.
    reports = [[row for row in text.splitlines() if row.startswith("group-shield ")] for text in logs]
    assert reports[0] == reports[1] == reports[2]
    rows = [list(map(int, row.split()[1:])) for row in reports[0]]
    assert all(len(row) == 13 for row in rows)
    assert [row[0] for row in rows] == [int(frame.split()[1]) for frame in frames]
    starts = []
    for seat in range(3):
        offset = 1 + 4 * seat
        yard = [(row[0], *row[offset:offset+4]) for row in rows]
        # The activation frame has already ticked both timers once.
        active = [entry for entry in yard if entry[1] > 0]
        assert [r[1] for r in active] == list(range(95, 0, -1)), (seat, active[:2], active[-2:], len(active))
        assert all(outage - cover == 165 - 96 and hp == 400 for _, cover, outage, hp, _ in active)
        starts.append(active[0][0])
        outage = [entry for entry in yard if entry[2] > 0]
        assert [r[2] for r in outage] == list(range(164, 0, -1)), (seat, outage[:2], outage[-2:], len(outage))
        assert [r[0] for r in outage] == list(range(starts[-1], starts[-1] + 164))
        # House AI recalculates actual power independently of timer expiry.
        assert all(supply == 0 for _, _, _, _, supply in outage[1:-1])
        for tick in (starts[-1] - 1, starts[-1] + 170):
            assert (tick, 0, 0, 400, 300) in yard, (seat, tick)
    assert starts[0] < starts[1] < starts[2], starts
    # The full step comparison includes every building's protection timer.
    # The replay also tracks the recording (blue) player's own power outage.
    blue = [int(row.split(" shield ", 1)[1].split()[2])
            for row in replay.splitlines() if row.startswith("step ") and " shield " in row]
    assert [t for t in blue if t > 0] == [row[6] for row in rows if row[6] > 0]
    print(f"Three shields at frames {starts}, power restored for all seats and replay verified")


def play(exe, root, mode, cable=None):
    settings = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
                    SDL_AUDIO_DRIVER="dummy", RA2_IPX_LOCAL="", RA2_IPX_PEERS="",
                    RA2_TEST_NETWORK_MENU=mode, RA2_TEST_NETWORK_PORT="43317" if cable else match_port(),
                    RA2_CONFIG_READONLY="1", PYTHONDONTWRITEBYTECODE="1")
    for key in ("RA2_TRIAL_RUNNER", "RA2_TEST_LAN_END", "RA2_TEST_NETWORK_GUEST"):
        settings.pop(key, None)
    clients = []
    group = mode == "group"
    deadline = time.monotonic() + (360 if group else 90 if mode == "scouts" else 180)
    try:
        for seat in range(3 if group else 2):
            lang = "en" if seat == 1 else "zh"
            game = root / str(seat)
            game.mkdir()
            # Test both an explicit selection and the built-in field.
            (game / "High ground.yrm").write_bytes(group_field() if group else field())
            env = dict(settings, HOME=str(game), XDG_CONFIG_HOME=str(game), XDG_DATA_HOME=str(game))
            if cable:
                env = cable.environment(env, seat)
                env["RA2_TEST_NETWORK_PORT"] = cable.ports[seat]
            if seat:
                env["RA2_TEST_NETWORK_GUEST"] = str(seat)
            if seat == 1:
                env["RA2_CONFIG_READONLY"] = "0"
            log = root / f"{seat}.log"
            with log.open("wb") as stream:
                proc = subprocess.Popen([exe, "--menu", "--self-test", "--language", lang],
                                        env=env, cwd=game, stdout=stream, stderr=subprocess.STDOUT,
                                        start_new_session=True)
            clients.append((proc, log))
        while any(proc.poll() is None for proc, _ in clients):
            if any(proc.poll() not in (None, 0) for proc, _ in clients) or time.monotonic() > deadline:
                raise AssertionError("\n".join(f"{log.name}: {log.read_text()[-1200:]}" for _, log in clients))
            if cable:
                cable.pump()
            else:
                time.sleep(.1)
        logs = [log.read_text() for _, log in clients]
        for (proc, _), data in zip(clients, logs):
            assert not proc.returncode and "Sanitizer" not in data and "runtime error:" not in data, data[-1200:]
            if cable:
                assert "direct cable at 38400 baud" in data, data[-900:]
            assert data.count("returned to LAN with map, role and port retained") == 1, data[-1200:]
        # Only seat 2 checks Record game. The other players keep their
        # read-only profiles. Watch the result without a peer or cable.
        recordings = list(root.glob("*/ra2-decomp/replays/*.rec"))
        assert len(recordings) == 1 and recordings[0].name.endswith("-P2.rec"), recordings
        game = root / "1"
        options = ["--battlefield", "High ground.yrm"] if mode in ("bases", "group") else []
        offline = dict(settings, HOME=str(game), XDG_CONFIG_HOME=str(game), XDG_DATA_HOME=str(game))
        replay = subprocess.run([exe, "--game-dir", game, "--mission-test", "--self-test",
                                 "--language", "zh", "--replay-file", recordings[0], *options],
                                 cwd=game, env=offline, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                 text=True, errors="replace", timeout=180 if group else 120)
        assert replay.returncode == 0 and "playback finished" in replay.stdout, replay.stdout[-1000:]
        def trace(text):
            return [row for row in text.splitlines() if row.startswith(("step ", "result "))]
        assert trace(logs[1]) and trace(logs[1]) == trace(replay.stdout)
        if group:
            frames = [[s for s in log.splitlines() if s.startswith("group ")] for log in logs]
            assert len(frames[0]) >= 450 and frames[0] == frames[1] == frames[2]
            check_group_shields(logs, frames[0], replay.stdout)
            planes = [[line for line in log.splitlines() if line.startswith("air ")] for log in logs]
            assert planes[0] == planes[1] == planes[2]
            assert {int(p.split()[2]) for p in planes[0]} == {0, 1, 2}
            assert any(int(p.split()[6]) > 0 for p in planes[0])
            for seat, log in enumerate(logs):
                assert f"seats 3 local {seat} links 2" in log
                assert "starts (44, 44), (80, 80), (80, 44)" in log
                assert ("TRIAL WON" if seat == 2 else "TRIAL LOST") in log
            print("Three menus returned with the correct seat after the group game")
        elif mode == "river":
            # Starting units follow the move-and-retreat script, not the
            # barracks and infantry orders of the empty-field exercise.
            frames = [[s for s in log.splitlines() if s.startswith("pair ")] for log in logs]
            assert len(frames[0]) > 460 and frames[0] == frames[1]
            for seat, (log, outcome) in enumerate(zip(logs, ("TRIAL WON", "TRIAL LOST")), 1):
                orders = [s for s in log.splitlines() if s.startswith("start-order ")]
                assert orders == [f"start-order {frame} {seat} 1 1" for frame in (160, 460)], orders
                assert outcome in log and "2 bridge repair huts" in log, log[-500:]
            assert b'"river":true' in recordings[0].read_bytes() and "2 bridge repair huts" in replay.stdout
            print(f"Both menus retained Alder Crossing, {len(frames[0])} matching frames and replay")
        elif mode in ("bases", "strait"):
            check_bases(logs, tools=False)
            if mode == "strait":
                check_fleet(logs)
        else:
            states = [re.search(r"scout LAN (\d+), TRIAL (WON|LOST), (1 remaining, \d+ HP)", s) for s in logs]
            assert all(states), logs
            a, b = states
            assert a[1] == b[1] and a[2] != b[2] and a[3] == b[3], logs
            print(f"Both menus returned after {a[1]} scout frames, {a[3]}")
    finally:
        for proc, _ in clients:
            if proc.poll() is None:
                os.killpg(proc.pid, signal.SIGTERM)
            proc.wait(timeout=5)


if __name__ == "__main__":
    modes = (sys.argv[2][2:],) if sys.argv[2:] in (["--group"], ["--strait"], ["--river"]) else ("scouts", "bases")
    for mode in modes:
        with TemporaryDirectory(prefix="ra2 menu LAN ") as directory:
            play(Path(sys.argv[1]).resolve(strict=True), Path(directory), mode)
