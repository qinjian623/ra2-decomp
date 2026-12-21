#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare every engine tick in multiplayer games on loopback."""
import os
from pathlib import Path
import signal
import subprocess
import sys
from tempfile import TemporaryDirectory
import time

from lan_test_port import match_port, wait_for_host


def lose_host(exe, root):
    # Keep the third seat vacant so neither peer leaves the lobby to load the map.
    script = Path(__file__).resolve().with_name("mission_test.py")
    port = match_port()
    children = []

    def start(seat):
        work = root / f"lost-host-{seat}"
        work.mkdir()
        env = dict(os.environ, HOME=str(work), TMPDIR=str(work), XDG_CONFIG_HOME=str(work),
                   SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy",
                   RA2_CONFIG_READONLY="1", RA2_TEST_LAN_END="lost-host")
        args = [sys.executable, script, "--interactive", exe, "--self-test", "--base-battle",
                "--host" if seat == 1 else "--join", "--port", port, "--players", "3",
                "--seat", str(seat), "--language", "en"]
        path = work / "output"
        with path.open("wb") as stream:
            child = subprocess.Popen(args, cwd=work, env=env, stdout=stream,
                                     stderr=subprocess.STDOUT, start_new_session=True)
            children.append((child, path))
        return child, path

    def wait_for(path, message):
        deadline = time.monotonic() + 30
        while message not in path.read_text(errors="replace"):
            if any(p.poll() is not None for p, _ in children) or time.monotonic() >= deadline:
                raise AssertionError((message, [log.read_bytes()[-700:] for _, log in children]))
            time.sleep(.05)

    try:
        guest, report = start(2)
        wait_for(report, "ra2: waiting for host")
        time.sleep(5.5)  # No timeout before the first announcement.
        assert guest.poll() is None, report.read_bytes()[-700:]
        host, _ = start(1)
        wait_for(report, "seat 1 joined the lobby")
        # A brief interruption followed by renewed announcements must reset
        # the timer. Only our isolated host and its launcher receive signals.
        os.killpg(host.pid, signal.SIGSTOP)
        time.sleep(1.5)
        os.killpg(host.pid, signal.SIGCONT)
        time.sleep(1)
        assert guest.poll() is None and host.poll() is None, report.read_bytes()[-700:]
        stopped = time.monotonic()
        os.killpg(host.pid, signal.SIGKILL)
        result = guest.wait(timeout=15)
        elapsed = time.monotonic() - stopped
        log = report.read_text(errors="replace")
        assert result == 30 and 4 <= elapsed < 15, (result, elapsed, log[-700:])
        assert "ra2: LAN 30 - The other player stopped responding" in log, log[-700:]
        print(f"Guest detected a lost lobby host after {elapsed:.2f}s", flush=True)
    finally:
        for child, _ in children:
            if child.poll() is None:
                try:
                    os.killpg(child.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
        for child, _ in children:
            child.wait(timeout=5)


def query_third_adapter(exe, port, env, work, seat=None):
    # The old query has a zero seat byte. A repeated query by the same
    # known player must also receive the original 40-digit response.
    options = dict(env, RA2_IPX_LOCAL="127.82.66.3", RA2_IPX_PEERS="127.82.66.1")
    options.pop("RA2_TRIAL_REQUEST_SEAT", None)
    if seat is not None:
        options["RA2_TRIAL_REQUEST_SEAT"] = str(seat)
    result = subprocess.run([exe, "--request-rules", port], cwd=work, env=options,
                            capture_output=True, timeout=12)
    prefix = b"ra2-rules "
    replies = [line[len(prefix):] for line in result.stdout.splitlines() if line.startswith(prefix)]
    assert result.returncode == 0 and len(replies) == 1 and len(replies[0]) == 40 and replies[0].isdigit(), (
        result.returncode, result.stdout[-500:], result.stderr[-500:])


def overlapping_requests(exe, port, env, work, host):
    # Two fresh guests ask for the last seat before either has loaded
    # its map. Exactly one gets an offer. It must expire if left unused.
    requests = []
    try:
        for adapter in (2, 3):
            options = dict(env, RA2_IPX_LOCAL=f"127.82.66.{adapter}", RA2_IPX_PEERS="127.82.66.1",
                           RA2_TRIAL_REQUEST_SEAT="3")
            requests.append(subprocess.Popen([exe, "--request-rules", port], cwd=work, env=options,
                                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT))
        logs = [child.communicate(timeout=12)[0] for child in requests]
        results = sorted(child.returncode for child in requests)
        assert results == [0, 32] and host.poll() is None, (results, logs)
        assert sum(log.count(b"ra2-rules ") for log in logs) == 1, logs
        assert not any(b"Sanitizer" in log or b"runtime error:" in log for log in logs), logs
    finally:
        for child in requests:
            if child.poll() is None:
                child.kill()
            child.wait(timeout=5)
    # The lost guest below keeps the room open for more than five seconds.
    # The final guest must then be allowed to join from either adapter.
    print("Two requests for seat 3 produced one offer and one busy reply", flush=True)


def lose_guest(exe, port, args, env, work, host, report):
    # Claim seat two from the third test adapter, then lose it without a
    # NET_SIGN_OFF packet. The next process uses the normal seat-two address.
    with TemporaryDirectory(dir=work) as scratch, (work / "lost").open("wb") as stream:
        child = subprocess.Popen(args, cwd=work, env=dict(env, TMPDIR=scratch, RA2_TEST_LAN_END="other-seat"),
                                 stdout=stream, stderr=subprocess.STDOUT, start_new_session=True)
        try:
            deadline = time.monotonic() + 25
            while "seat 2 joined the lobby" not in report.read_text(errors="replace"):
                assert child.poll() is None and host.poll() is None and time.monotonic() < deadline, (
                    report.read_bytes()[-600:], (work / "lost").read_bytes()[-600:])
                time.sleep(.05)
        finally:
            if child.poll() is None:
                # Only our isolated guest and its launcher. SDL can translate
                # SIGTERM into a graceful window close and sign the player off.
                os.killpg(child.pid, signal.SIGKILL)
            child.wait(timeout=5)
    query_third_adapter(exe, port, env, work, seat=2)
    assert "expired seat 2" not in report.read_text(errors="replace"), report.read_bytes()[-800:]
    deadline = time.monotonic() + 12
    while "expired seat 2" not in report.read_text(errors="replace"):
        assert host.poll() is None and time.monotonic() < deadline, report.read_bytes()[-800:]
        time.sleep(.05)
    print("Host released the silent guest's seat before a replacement joined", flush=True)


def occupied_seat(exe, port, args, env, work, children):
    # The replacement in seat two now uses adapter two. Wait for the new
    # arrival, excluding both of the earlier arrivals in this rejoin test.
    report = children[0][1]
    deadline = time.monotonic() + 25
    while "seat 2 joined the lobby" not in report.read_text(errors="replace").rsplit("reopened seat 2", 1)[-1]:
        assert time.monotonic() < deadline and all(child.poll() is None for child, _ in children), (
            [log.read_bytes()[-800:] for _, log in children])
        time.sleep(.05)
    query_third_adapter(exe, port, env, work)
    wrong = args.copy()
    wrong[wrong.index("--seat") + 1] = "2"
    with subprocess.Popen(wrong, cwd=work, env=dict(env, RA2_TEST_LAN_END="other-seat"),
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT, start_new_session=True) as attempt:
        try:
            log, _ = attempt.communicate(timeout=18)
        except subprocess.TimeoutExpired:
            # The faulty path would have launched the full game. Stop both
            # it and its private launcher, leaving the existing guests alone.
            try:
                os.killpg(attempt.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            raise
        assert attempt.returncode == 32 and b"seat 2 is in use" in log, (attempt.returncode, log[-1000:])
        assert b"received host settings" not in log
        assert b"Sanitizer" not in log and b"runtime error:" not in log, log[-1000:]
    assert all(child.poll() is None for child, _ in children)
    print("Only the new guest was asked to choose a free seat. Retrying as seat 3", flush=True)


def match(exe, root, count, field=None, starts=None, air=False, teams=None, computers=0, difficulty=None, rejoin=False, follow=False, navy=False):
    script = Path(__file__).resolve().with_name("mission_test.py")
    port = match_port()
    children = []
    labels = ("同名", "" if rejoin else "同名", "桥𠀀北青石站", "", "Map 5", "山峰", "North", "白云")
    try:
        for i in range(count):
            if (follow or rejoin) and i == 1:
                wait_for_host(*children[0])
            work = root / f"{count}-{i}"
            work.mkdir()
            env = dict(os.environ, HOME=str(work), XDG_CONFIG_HOME=str(work), RA2_CONFIG_READONLY="1",
                       SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy",
                       RA2_TEST_LAN_END="group-loss", RA2_TEST_LAN_NAMES=",".join(labels[:count]))
            args = [sys.executable, script, "--interactive", exe, "--self-test", "--base-battle",
                    "--join" if i else "--host", "--port", port, "--players", str(count + computers), "--computers", str(computers),
                    "--seat", str(i + 1), "--language", "zh" if i % 2 else "en"]
            use_rules = (i and follow) or (rejoin and i == 2)
            if use_rules:
                args = [sys.executable, script, "--interactive", exe, "--self-test", "--join",
                        "--port", port, "--seat", str(i + 1), "--use-host-rules"]
            else:
                if difficulty:
                    args += ["--difficulty", difficulty]
                if teams:
                    args += ["--teams", *map(str, teams)]
                if count == 3 and not computers:
                    args.append("--fog")
                if air:
                    args.append("--air-support")
                if navy:
                    args.append("--naval-support")
            if follow and i == 1 and field:
                # Retry immediately on the same adapter. A resume mismatch,
                # then forgetting the map, must leave the seat free for the
                # correctly configured player launched below.
                for extra, expected in ((["--resume"], 52), ([], 21)):
                    attempt = subprocess.run([*args, *extra], cwd=work, capture_output=True, timeout=15,
                                             env=dict(env, RA2_TRIAL_REQUEST_SEAT="2"))
                    log = attempt.stdout + attempt.stderr
                    assert attempt.returncode == expected and children[0][0].poll() is None, (
                        attempt.returncode, log[-1000:])
                    assert b"Sanitizer" not in log and b"runtime error:" not in log, log[-1000:]
            if (air or computers) and i % 2:
                args.append("--engine-sidebar")
            if field:
                args += ["--battlefield", str(field)]
                if starts and not use_rules:
                    args += ["--starts", *map(str, starts)]
            if rejoin and i == 1:
                host, report = children[0]
                overlapping_requests(exe, port, env, work, host)
                lose_guest(exe, port, args, env, work, host, report)
                # Wait for the host to notice the withdrawal before starting a
                # fresh guest in slot 2. Slot 3 has not yet joined.
                previous = subprocess.run([*args, "--player-name=旧昵称"], cwd=work,
                                          env=dict(env, RA2_TEST_LAN_END="cancel-seated"),
                                          capture_output=True, text=True, timeout=25)
                assert previous.returncode == 0 and "LAN wait cancelled" in previous.stdout, (
                    previous.returncode, previous.stdout[-400:], previous.stderr[-400:])
                deadline = time.monotonic() + 8
                while "reopened seat 2" not in report.read_text(errors="replace"):
                    assert time.monotonic() < deadline and host.poll() is None, report.read_text()[-800:]
                    time.sleep(.05)
                print("Host stayed in the lobby after seat 2 cancelled", flush=True)
            if rejoin and i == 2:
                occupied_seat(exe, port, args, env, work, children)
            if labels[i]:
                args.append("--player-name=" + labels[i])
            path = work / "output"
            with path.open("wb") as stream:
                child = subprocess.Popen(args, cwd=work, env=env, stdout=stream,
                                         stderr=subprocess.STDOUT, start_new_session=True)
            children.append((child, path))
        deadline = time.monotonic() + 240
        while any(p.poll() is None for p, _ in children):
            if any(p.poll() not in (None, 0) for p, _ in children) or time.monotonic() > deadline:
                break
            time.sleep(.1)
        # Use the winner's timeline as reference. The four-player host
        # surrenders early, so it sees only the common prefix.
        reference = planes = scores = landings = None
        surrender = 450 if air else 320
        for i in reversed(range(count)):
            child, path = children[i]
            lines = path.read_text(errors="replace").splitlines()
            assert child.poll() == 0, (i, child.poll())
            assert f"seats {count} local {i} links {count - 1}" in lines
            if (follow and i) or (rejoin and i == 2):
                assert f"ra2: received host settings, {count} players, {computers} computers, seat {i+1}" in lines
            if teams:
                assert "ra2: starting teams " + " ".join(map(str, teams)) in lines
            frames = [line for line in lines if line.startswith("group ")]
            assert any("Chinese LAN chat" in line for line in lines)
            assert "ra2: live LAN names in seat order OK" in lines
            allies = sum(1 << seat for seat in range(count)
                         if seat == i or (teams and teams[i] and teams[i] == teams[seat]))
            assert f"ra2: team chat mask {allies} OK" in lines
            if count == 3 and not computers and not teams:
                assert "ra2: alliance request, acceptance, team chat and break OK" in lines
            if count == 3 and not computers and teams and tuple(teams) == (0, 1, 1):
                assert f"ra2: beacon recipient {int(i != 0)} OK" in lines
            assert sum("dropped 8 packets" in line for line in lines) == 4
            if reference is None:
                reference = frames
                assert len(frames) >= (410 if teams else 450)
                if computers:
                    # Include the original engine's AI in each peer's state
                    # and verify it actually deploys, builds and trains.
                    first = list(map(int, frames[0].split()[4:]))
                    assert first == [0, 0, 10000] * count + [0, 0, 20000] * computers
                    for slot in range(count, count + computers):
                        at = 4 + slot * 3
                        assert any(int(f.split()[at]) >= 3 for f in frames)
                        assert any(int(f.split()[at+1]) > 0 for f in frames)
                assert any(line.endswith("TRIAL WON") for line in lines)
            elif teams and teams[count - 1] and teams[i] == teams[count - 1]:
                assert len(frames) == len(reference)
                assert any(line.endswith("TRIAL WON") for line in lines)
            elif count == 4 and not computers and i == 0:
                assert len(frames) == surrender and "ra2: host surrendered" in lines
            else:
                assert len(frames) == len(reference)
                assert any(line.endswith("TRIAL LOST") for line in lines)
            tally = [tuple(map(int, line.split()[1:])) for line in lines if line.startswith("result ")]
            if len(frames) == len(reference):
                if scores is None:
                    scores = tally
                    expected = [(i + 1, teams[i] if teams else 0, int(i >= count)) for i in range(count + computers)]
                    assert [row[:3] for row in scores] == expected, scores
                    assert any(row[4] for row in scores), scores
                assert tally == scores, (i, tally, scores)
            else:
                assert not tally
            if navy:
                assert "ra2: local dock " in "\n".join(lines)
                observations = [s for s in lines if s.startswith(("ra2: AI infantry ", "ra2: AI ferry crossed",
                                                                    "ra2: landing from ", "ra2: AI landing attack"))]
                for seat in range(count + 1, count + computers + 1):
                    assert any(s.startswith(f"ra2: seat {seat} embarked infantry ") for s in lines)
                assert any("hit enemy seat 1" in s for s in observations)
                assert any("AI landing attack OK" in s for s in observations)
                if landings is None:
                    landings = observations
                assert observations == landings
            if air:
                trace = [s for s in lines if s.startswith("air ")]
                if planes is None:
                    planes = trace
                    assert {int(s.split()[2]) for s in trace} == set(range(count))
                    assert any(int(s.split()[6]) > 0 for s in trace)
                assert trace and trace == [s for s in planes if int(s.split()[1]) <= len(frames)]
            for n, frame in enumerate(frames):
                assert frame == reference[n], (i, frame, reference[n])
        print(f"{count} humans, {computers} computers, {len(reference)} ticks, 32 drops per player, all shared ticks identical")
    except BaseException:
        for _, path in children:
            log = path.read_text(errors="replace").splitlines()
            print(path.parent.name, *[s for s in log if not s.startswith("group ")][-20:], sep="\n")
        raise
    finally:
        for child, _ in children:
            if child.poll() is None:
                os.killpg(child.pid, signal.SIGTERM)
            child.wait(timeout=5)


if __name__ == "__main__":
    with TemporaryDirectory(prefix="IPX seats ") as tmp:
        if "--rejoin" in sys.argv[2:] or "--host-exit" in sys.argv[2:]:
            lose_host(Path(sys.argv[1]).resolve(), Path(tmp))
            if "--rejoin" in sys.argv[2:]:
                match(Path(sys.argv[1]).resolve(), Path(tmp), 3, rejoin=True)
            sys.exit(0)
        if "--team-four" in sys.argv[2:]:
            match(Path(sys.argv[1]).resolve(), Path(tmp), 3, teams=(4, 4, 0))
            sys.exit(0)
        if "--mixed" in sys.argv[2:]:
            exe = Path(sys.argv[1]).resolve()
            for label, teams in (("allied", (1, 1, 2, 2)), ("opposed", (3, 4, 3, 4))):
                root = Path(tmp) / label
                root.mkdir()
                match(exe, root, 2, teams=teams, computers=2)
            sys.exit(0)
        if "--full" in sys.argv[2:]:
            from base_map_test import eight_starts
            field = Path(tmp) / "八人高原.yrm"
            field.write_bytes(eight_starts())
            match(Path(sys.argv[1]).resolve(), Path(tmp), 8, field, tuple(range(8, 0, -1)),
                  teams=(1, 2, 3, 4, 1, 2, 3, 4))
            assert field.read_bytes() == eight_starts()
            sys.exit(0)
        for count in (3, 4):
            teams = ((0, 1, 1) if count == 3 else (1, 2, 1, 2)) if "--teams" in sys.argv[2:] else None
            match(Path(sys.argv[1]).resolve(), Path(tmp), count, air="--air-support" in sys.argv[2:], teams=teams)
