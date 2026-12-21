#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run both game windows, from loading the map to closing the result panel."""
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory
import time

from lan_test_port import match_port


def check_bases(logs, tools=True, initial=10000, engineers=False):
    red, blue = ([line for line in data.splitlines() if line.startswith("pair ")] for data in logs)
    if len(red) != len(blue) or not red:
        raise AssertionError(f"Different LAN frame counts: {len(red)}, {len(blue)}")
    deployed = trained = False
    for n, (left, right) in enumerate(zip(red, blue), 1):
        if left != right:
            raise AssertionError(f"Base battles diverged at step {n}\n{left}\n{right}")
        frame, _, _, buildings, army, money, opponents, troops, credits = map(int, left.split()[1:])
        # Main_Loop can set the result without advancing the final frame.
        assert frame == n or (frame == n-1 and n == len(red))
        if n == 1:
            assert money == credits == initial, (money, credits, initial)
        if engineers:
            deployed |= buildings == 2 and opponents == 1
            trained |= army == 1 and troops == 0 and money == initial - 280 and credits == initial
        else:
            deployed |= buildings == opponents == 2
            trained |= army > 0 and troops > 0 and money < initial and credits < initial
    assert deployed and trained and buildings > 0 and opponents == 0
    if engineers:
        a, b = ([line.split()[2:] for line in data.splitlines() if line.startswith("yard ")] for data in logs)
        assert len(a) == len(red) and a == b and buildings == 3 and army == 0
        assert a[320] == ["1", "400"] and a[-1] == ["0", "400"], (a[320], a[-1])
    if tools:
        # Compare events after execution. Packet reception order and UI
        # selection are local to each process.
        a, b = ([line.split()[1:] for line in data.splitlines() if line.startswith("service ")] for data in logs)
        if a != b:
            raise AssertionError(f"Different building orders\n{a}\n{b}")
        orders = [(player, action) for _, player, action, *_ in a]
        assert orders == [("0", "rally"), ("1", "rally"), ("1", "sell"), ("1", "repair")], orders
        assert a[1][3] == a[2][3] and a[1][3] != a[3][3], "wrong sale or repair target"
    for data, result in zip(logs, ("TRIAL WON", "TRIAL LOST")):
        assert f"base LAN {frame}, {result}, buildings {buildings} vs 0" in data
    action = "Red captured blue's yard." if engineers else "Both players deployed and trained units."
    print(f"{action} {frame} identical LAN frames, red won.")


def log_excerpt(log):
    data = log.read_text(errors="replace")
    # Preserve the failing source line even when the sanitizer backtrace
    # is longer than the last few game ticks.
    begin = next((data.index(marker) for marker in ("runtime error:", "ERROR: AddressSanitizer:",
                                                    "ERROR: LeakSanitizer:") if marker in data), None)
    if begin is None:
        return data[-1400:]
    return data[max(0, begin - 200):begin + 1200]


def check_air(logs):
    pilots = [[tuple(map(int, line.split()[1:])) for line in data.splitlines() if line.startswith("air ")]
              for data in logs]
    assert pilots[0] and pilots[0] == pilots[1], "aircraft states differ"
    assert {p[1] for p in pilots[0]} == {0, 1}
    pilot = [p for p in pilots[0] if p[1] == 0]
    first = next(p[0] for p in pilot if p[5] > 0 and p[6] < 8)
    landed = next(p[0] for p in pilot if p[0] > first and p[5] == 0 and p[6] < 8)
    full = next(p[0] for p in pilot if p[0] > landed and p[6] == 8)
    assert any(p[0] > full and p[5] > 0 and p[6] < 8 for p in pilot)
    print(f"Both clients saw the first hit at {first}, landing at {landed}, reload at {full} and a second strike.")


def check_fleet(logs, *, channel=False):
    surrender = 600 if channel else 465
    fleets = [[tuple(map(int, line.split()[1:])) for line in data.splitlines() if line.startswith("boat ")]
              for data in logs]
    assert fleets[0] and fleets[0] == fleets[1], "patrol positions or health differ"
    for seat in (0, 1):
        boat = [entry for entry in fleets[0] if entry[1] == seat and 310 <= entry[0] < surrender]
        assert len({entry[2:4] for entry in boat}) > 20, (seat, boat[:1], boat[-1:])
        assert min(entry[4] for entry in boat) < boat[0][4], (seat, boat[:1], boat[-1:])
    print("Both patrols sailed and exchanged fire.")


def play(exe, root, fields=None, bases=False, sight=None, credits=None, shields=False, air=False, engineers=False,
         navy=False, cable=None, strait=False, host_art=None):
    navy = navy or strait
    port = None if cable else match_port()
    # Exercise both a nameless peer and two different names. Include a full
    # nineteen-byte UTF-8 label, an option-like prefix and a literal '&'.
    names = ("桥𠀀北青石站", "-River & Pier") if cable or not bases else ("", "蓝队 2")
    base = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
                SDL_AUDIO_DRIVER="dummy", RA2_CONFIG_READONLY="1")
    script = Path(__file__).resolve().with_name("mission_test.py")
    clients = []
    results = []
    scores = []
    deadline = time.monotonic() + (230 if fields and air else 160 if fields or bases else 70)
    try:
        for role, lang in (("--host", "zh"), ("--join", "en")):
            log = root / lang
            seat = len(clients)
            env = cable.environment(base, seat) if cable else base
            env = dict(env, RA2_TEST_LAN_NAMES=",".join(names))
            host_music = not (cable or fields or bases or seat)
            if host_music:
                # The host can use a local soundtrack without making the
                # other machine carry the same INI, WAV or translation.
                from trial_score_test import fixtures
                songs = root / "房主的音乐"
                songs.mkdir(exist_ok=True)
                fixtures(songs, "md")
                env = dict(env, RA2_TEST_LAN_END="music", RA2_TEST_SCORE="1")
            if cable and not bases:
                env = dict(env, RA2_TEST_LAN_END="speed")
            link = ["--serial", cable.ports[seat]] if cable else ["--port", port]
            args = [sys.executable, script, "--interactive", exe, "--self-test", role,
                    *link, "--language", lang]
            if names[seat]:
                args.append("--player-name=" + names[seat])
            if host_music:
                args.extend(["--game-dir", songs])
            if not seat and host_art:
                args.extend(["--game-dir", host_art])
            if fields:
                args.extend(["--battlefield", fields[len(clients)]])
            if bases:
                args.append("--base-battle")
            if shields:
                args.append("--shields")
            if air:
                args.append("--air-support")
            if engineers:
                args.append("--engineers")
                if role == "--host":
                    args.extend(["--resolution", "1280x720"])
            if navy:
                args.append("--strait" if strait else "--naval-support")
            if air or engineers or navy:
                # Different panels must leave the generated rules and events in sync.
                if role == "--host":
                    args.append("--engine-sidebar")
            if credits:
                args.extend(["--credits", str(credits)])
            if sight:
                args.append(sight)
            with log.open("wb") as out:
                clients.append((subprocess.Popen(args, cwd=root, env=env, stdout=out,
                                                 stderr=subprocess.STDOUT, start_new_session=True), log))
        # Report an error on either process as soon as it occurs. If the
        # guest can't read the map, the host is still waiting in its lobby.
        while any(child.poll() is None for child, _ in clients):
            failed = next((child for child, _ in clients if child.poll() not in (None, 0)), None)
            if failed or time.monotonic() >= deadline:
                logs = "\n".join(f"{log.name} ({child.poll()})\n{log_excerpt(log)}"
                                 for child, log in clients)
                raise AssertionError(f"LAN {'failed' if failed else 'timed out'}\n{logs}")
            if cable:
                cable.pump()
            else:
                time.sleep(.05)
        for client, log in clients:
            data = log.read_text()
            assert "ra2: live LAN names in seat order OK" in data, log_excerpt(log)
            if cable:
                assert "direct cable at 38400 baud" in data, data[-900:]
            scores.append([tuple(map(int, line.split()[1:])) for line in data.splitlines() if line.startswith("result ")])
            if not client.returncode and data.count("ra2: Chinese LAN chat, Enter, Esc, composition and shortcuts OK") != 1:
                raise AssertionError(f"Chat did not reach both clients\n{data[-900:]}")
            if bases:
                if client.returncode or "Sanitizer" in data or "runtime error" in data:
                    raise AssertionError(f"Base LAN failed ({client.returncode})\n{data[-2100:]}")
                results.append(data)
                continue
            print(data, end="")
            match = re.search(r"scout LAN (\d+), (TRIAL WON|TRIAL LOST|DRAW), ([01]) remaining, (\d+) HP", data)
            if client.returncode or not match or "Sanitizer" in data or "runtime error" in data:
                raise AssertionError(f"native scout match failed ({client.returncode})")
            results.append(match.groups())
        assert len(scores[0]) == 2 and scores[0] == scores[1], scores
        assert [row[:3] for row in scores[0]] == [(1, 0, 0), (2, 0, 0)], scores
        if bases:
            if host_art:
                labels = ("Kite model TWIN",) if air else ("Fixer infantry MENDER",) if engineers else (
                    "Hub building OUTPOST", "Post cameo")
                for image in labels:
                    assert re.search(rf"ra2: {image}.*draws [1-9]", results[0]) and image not in results[1], results[0][-700:]
                print(f"Only host uses {', '.join(labels)}. Both peers agree.")
            assert [row[3] for row in scores[0]] == [1, 0], scores
            if engineers:
                assert "trial display 1280x720" in results[0] and "trial display" not in results[1]
            if air:
                check_air(results)
            if navy:
                check_fleet(results, channel=bool(fields))
            elif shields:
                a, b = ([line.split()[1:] for line in log.splitlines() if line.startswith("cover ")] for log in results)
                # The activation step has already advanced the 96-tick timer once.
                assert a == b and [int(row[1]) for row in a] == list(range(95, 0, -1)), (a[:2], b[:2], len(a), len(b))
                assert len({row[-1] for row in a}) == 1 and 0 < int(a[0][-1]) < 400
                assert all(int(row[2]) - int(row[1]) == 165 - 96 for row in a)
            return check_bases(results, tools=not (fields or sight or shields or air or engineers or navy),
                               initial=credits or 10000, engineers=engineers)
        if not fields and not cable:
            for i, (_, log) in enumerate(clients):
                text = log.read_text()
                assert ("local music during LAN match OK" in text) == (i == 0)
                # ThemeClass::Is_Allowed only checks Scenario in single-player.
                # The host can play Crossing as well as the three initial tracks.
                counts = re.findall(r"ra2: (\d+) local music tracks", text)
                assert counts == (["4"] if i == 0 else []), text[-1000:]
        if cable:
            for _, log in clients:
                assert "host speed changes 15 12 15 20 OK" in log.read_text()
        a, b = results
        draw = a[1:] == b[1:] == ("DRAW", "0", "0")
        if not draw:
            assert sorted(row[5:7] for row in scores[0]) == [(0, 1), (1, 0)], scores
            assert [row[3] for row in scores[0]] == [int(x[1] == "TRIAL WON") for x in results], scores
        winner = ({a[1], b[1]} == {"TRIAL WON", "TRIAL LOST"} and a[2] == b[2] == "1"
                  and a[3] == b[3] and 0 < int(a[3]) < 120)
        if (a[0] != b[0] or not (draw or winner) or
                (not fields and (int(a[0]) < 300 or not winner))):
            raise AssertionError(f"inconsistent results: {results}")
    finally:
        for client, _ in clients:
            if client.poll() is None:
                try:
                    os.killpg(client.pid, 15)
                except ProcessLookupError:
                    pass
                client.wait(timeout=5)


if __name__ == "__main__":
    with TemporaryDirectory(prefix="game windows ") as tmp:
        art = None
        if "--local-art" in sys.argv:
            if "--air-support" in sys.argv or "--engineers" in sys.argv:
                from unit_art import write
            else:
                from outpost_art import write
            art = Path(tmp)/"房主的图片"
            art.mkdir()
            write(art)
        play(Path(sys.argv[1]).resolve(strict=True), Path(tmp), host_art=art, bases="--base-battle" in sys.argv[2:],
             shields="--shields" in sys.argv, air="--air-support" in sys.argv, engineers="--engineers" in sys.argv,
             navy="--naval-support" in sys.argv, strait="--strait" in sys.argv,
             credits=int(sys.argv[sys.argv.index("--credits")+1]) if "--credits" in sys.argv else None,
             sight=next((s for s in sys.argv[2:] if s in ("--shroud", "--fog")), None))
