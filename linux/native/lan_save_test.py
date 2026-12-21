#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Close both clients, relaunch on a new port, and check each local view."""
import json
import os
from pathlib import Path
import re
import signal
import subprocess
import sys
from tempfile import TemporaryDirectory
import time

sys.dont_write_bytecode = True
from lan_test_port import match_port, wait_for_host
from serial_match_test import Cable

DEFENSES = ("--base-battle", "--defenses")
UNITS = ("--base-battle", "--starting-units", "10")
ALLY = ("--base-battle", "--build-off-ally", "--teams", "1", "1", "2", "2")


def summary(text):
    return "\n".join(line for line in text.splitlines() if not line.startswith(
        ("save-tick ", "group ", "pair ", "step ", "air ")))[-1600:]


def play(exe, root, options=(), players=2, cpus=0, *, mode="new", readonly=None, bundle_env=None, cable=None, follow=False, ids=None, field=None):
    root.mkdir(exist_ok=True)
    port = None if cable else match_port()
    script = Path(__file__).with_name("mission_test.py").resolve()
    if bundle_env is None:
        command = [sys.executable, script, "--interactive", exe, "--self-test"]
    else:
        command = [exe, "--mission-test", "--self-test"]
    env = dict(os.environ if bundle_env is None else bundle_env, HOME=str(root),
               SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
               SDL_AUDIO_DRIVER="dummy", XDG_DATA_HOME=str(root / "data"),
               XDG_CONFIG_HOME=str(root / "config"), RA2_TEST_LAN_END="save")
    if mode == "save-exit":
        env["RA2_TEST_LAN_END"] = "save-exit"
    if mode == "resave":
        env["RA2_TEST_LAN_END"] = "save-again"
    if mode == "reload":
        # Only an explicit save ID may select an older frame.
        env["RA2_TRIAL_LAN_PREVIOUS"] = "1"
    if options == DEFENSES:
        env["RA2_TEST_LAN_DEFENSES"] = "1"
    if options == ALLY:
        env["RA2_TEST_LAN_ALLY"] = "1"
    for var in ("RA2_TEST_REPLAY_EXIT", "RA2_TEST_TRIAL_STORE", "RA2_CONFIG_READONLY"):
        env.pop(var, None)
    # Names follow the current connection, not the save file or player ID.
    prefix = "归来𠀀" if mode in ("load", "reload", "resave") else "出发𠀀"
    names = [prefix + str(i + 1) for i in range(players - cpus)]
    env["RA2_TEST_LAN_NAMES"] = ",".join(names)
    children = []
    try:
        for i in range(players - cpus):
            if follow and i == 1 and not ids:
                wait_for_host(*children[0])
            folder = root / str(i + 1)
            folder.mkdir(exist_ok=True)
            transport = ["--serial", cable.ports[i]] if cable else ["--port", port]
            opts = [*options, *transport, "--host" if i == 0 else "--join"]
            if players > 2:
                opts += ["--players", str(players), "--seat", str(i + 1), "--computers", str(cpus)]
            if follow and i:
                opts = ["--join", "--use-host-rules", *transport, "--seat", str(i + 1)]
                if "--river" in options:
                    opts.append("--river")
                if "--battlefield" in options:
                    opts.extend(["--battlefield", options[options.index("--battlefield") + 1]])
            if i and "--base-battle" in options:
                opts.append("--engine-sidebar")
            if mode in ("load", "resave", "reload", "mixed-frames") or (mode == "mixed-start" and i == 0):
                opts.append("--resume")
            if ids:
                opts = ["--load-network-save", ids[i + 1], *transport]
                if field:
                    opts.extend(["--battlefield", str(field)])
            if mode == "record":
                opts += ["--record-file", folder / "trial.rec"]
            opts.append("--player-name=" + names[i])
            log = folder / mode
            local = cable.environment(env, i) if cable else dict(env)
            if readonly == i:
                local["RA2_CONFIG_READONLY"] = "1"
            with log.open("wb") as out:
                proc = subprocess.Popen([*command, *opts, "--language", "en" if mode == "load" else "zh"],
                                        cwd=folder, stdout=out, stderr=subprocess.STDOUT,
                                        env=local, start_new_session=True)
            children.append((proc, log))
        expected = [45 if mode in ("mixed-start", "mixed-frames") else 0] * len(children)
        if mode == "save-exit":
            expected = [29, 0]  # Host sees a peer leave. Guest exits normally.
        limit = 310 if cpus and "--battlefield" in options else 225
        deadline = time.monotonic() + (30 if mode.startswith("mixed-") else limit)
        while time.monotonic() < deadline:
            status = [p.poll() for p, _ in children]
            if all(n is not None for n in status) or any(n not in (None, want) for n, want in zip(status, expected)):
                break
            if cable:
                cable.pump()
            else:
                time.sleep(.15)
        assert all(p.poll() == want for (p, _), want in zip(children, expected)), [
            (p.poll(), summary(log.read_text(errors="replace"))) for p, log in children]
        return [log.read_text() for _, log in children]
    finally:
        for proc, _ in children:
            if proc.poll() is None:
                try:
                    os.killpg(proc.pid, signal.SIGTERM)
                    proc.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    os.killpg(proc.pid, signal.SIGKILL)
                    proc.wait()


def trace(text):
    return {int(line.split()[1]): line for line in text.splitlines() if line.startswith("save-tick ")}


def pairs(text):
    return {int(line.split()[1]): line for line in text.splitlines() if line.startswith(("pair ", "group "))}


def check_strait(text, result, saved, seat):
    def boats(log):
        rows = (tuple(map(int, line.split()[1:])) for line in log.splitlines() if line.startswith("boat "))
        return [row for row in rows if row[0] > saved]

    original, restored = boats(text), boats(result)
    assert original and len(original) == len(restored), (seat, saved, len(original), len(restored))
    for before, after in zip(original, restored):
        assert before == after, (seat, saved, before, after)
    for owner in (0, 1):
        path = [row for row in restored if row[1] == owner]
        assert path and path[0][0] == saved + 1, (seat, owner, saved, path[:1])
        assert len({p[2:4] for p in path}) > 1, (seat, owner, path[0], path[-1])
        assert min(p[4] for p in path) < path[0][4], (seat, owner, path[0], path[-1])


def check_units(text, result, saved, seat, previous, count, players):
    assert 160 < saved < 405, saved
    for i in range(1, players + 1):
        roster = (f"starting seat {i}, 1 yards, {(count + 1) // 2} vehicles, "
                  f"{count // 2} infantry, 10000 credits")
        assert roster in text and roster not in result, (roster, summary(text), summary(result))
    for frame in (160, saved, saved + 1, 460):
        assert previous[frame].split()[4:] == ["1", str(count), "10000"] * players, previous[frame]
    # The second move uses a fresh A selection after restoring the checkpoint.
    orders = [line for line in text.splitlines() if line.startswith("start-order ")]
    assert len(orders) == 2 and orders[1:] == [
        line for line in result.splitlines() if line.startswith("start-order ")]
    for frame, row in zip((160, 460), orders):
        _, tick, owner, selected, moved = row.split()
        assert (int(tick), int(owner), int(selected)) == (frame, seat, count), row
        assert 0 < int(moved) <= count, row


def check_ally(text, result, saved, seat, previous):
    assert 190 <= saved < 265, saved
    # Each bit is a yard where this player can build. The same empty
    # footprints must be legal for the owning team and illegal for the other.
    assert f"ally-sites {seat} {3 if seat <= 2 else 12}" in text.splitlines()
    assert "ally-sites " not in result
    # Seats 1 and 3 own the first two plants even though they stand beside
    # seats 2 and 4. The latter keep their own orders ready across F6.
    first = ["2", "0", "9840", "1", "0", "9840"] * 2
    for frame in (saved, saved + 1, 270):
        assert previous[frame].split()[4:] == first, previous[frame]
    assert previous[340].split()[4:] == ["2", "0", "9840"] * 4, previous[340]
    for run in (text, result):
        rows = [line for line in run.splitlines() if line.startswith("ally-power ")]
        assert rows == [f"ally-power 270 5 {300 if seat % 2 else 200} 9840",
                        "ally-power 340 15 300 9840"], (seat, rows)


def list_seats(exe, root, files, serial, frame, bundle_env, *, previous=False, river=False):
    env = dict(os.environ if bundle_env is None else bundle_env, HOME=str(root),
               SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy",
               XDG_DATA_HOME=str(root / "data"), XDG_CONFIG_HOME=str(root / "config"), RA2_CONFIG_READONLY="1")
    script = Path(__file__).with_name("mission_test.py").resolve()
    command = [sys.executable, script, "--interactive", exe] if bundle_env is None else [exe, "--mission-test"]

    def run(*args, expected=0):
        result = subprocess.run([*command, *args], env=env, cwd=root, timeout=15, capture_output=True, text=True)
        assert result.returncode == expected and "Sanitizer" not in result.stderr, result.stderr[-600:]
        return result.stdout

    ids = {}
    for row in run("--list-network-saves").splitlines():
        stamp, kind, seat, people, cpus, tick, direct, field, key = row.split("\t")
        if (direct == "serial") != serial or key.startswith("previous-") != previous:
            continue
        assert key in {p.stem for p in files} and int(tick) == frame, row
        assert len(stamp) == 16 and kind in ("base", "airbase", "solo") and int(people) == len(files)
        assert 1 <= int(seat) <= len(files) and int(seat) not in ids
        assert f"p{int(cpus)+int(people)}-c{cpus}-s{seat}-{kind}-" in key
        if river:
            assert field == "/river", row
        else:
            assert "/" not in field and "\\" not in field
        ids[int(seat)] = key
    assert len(ids) == len(files), ids
    assert not run("--list-saves")
    run("--load-network-save", "../" + ids[1], expected=2)
    run("--load-network-save", ids[1], "--host", expected=2)
    run("--load-network-save", ids[1], "--players", "2", expected=2)
    run("--load-network-save", ids[1], "--computers", "0", expected=2)
    run("--load-network-save", ids[1], "--ai-levels", "hard", expected=2)
    run("--load-network-save", ids[1], "--resume", expected=2)
    run("--load-network-save", ids[1], *(["--port", "42953"] if serial else ["--serial", "COM1"]), expected=2)
    return ids


def match(exe, root, *args, bundle_env=None, serial=False, follow=False, listed=False):
    ids, field = None, None
    def game(mode):
        if not serial:
            return play(exe, root, *args, mode=mode, bundle_env=bundle_env, follow=follow, ids=ids, field=field)
        with Cable() as cable:
            result = play(exe, root, *args, mode=mode, cable=cable, ids=ids, field=field)
            assert min(cable.transferred) > 0
            return result

    first = game("new")
    stamps = set()
    for seat, text in enumerate(first, 1):
        if follow and seat > 1:
            assert "ra2: received host settings" in text
        matches = re.findall(rf"ra2: staged seat {seat} at (\d+-\d+-\d+)", text)
        stamp = matches[-1] if matches else None
        assert stamp and f"committed seat {seat} at frame" in text, summary(text)
        stamps.add(stamp)
    assert len(stamps) == 1, stamps
    saved, _, speed = map(int, stamps.pop().split("-"))
    assert speed == (3 if args and "--base-battle" in args[0] else 0), speed
    network = root / "data" / "ra2-decomp" / "trials" / "network"
    files = [p for p in network.glob("*.zip") if p.name.startswith("serial-") == serial]
    assert not list(network.glob(".pending-*"))
    assert len(files) == len(first), files
    original = {p: p.read_bytes() for p in files}
    # ZIP_STORED includes the raw engine save, comments, and settings.
    for content in original.values():
        for encoding in ("utf-8", "utf-16le"):
            assert "出发𠀀".encode(encoding) not in content
    assert all(p.stat().st_mode & 0o077 == 0 for p in files)
    if not args and bundle_env is None and not serial:
        # One readonly player cannot confirm the save. Neither side may
        # change the previous checkpoint or leave an unpublished archive.
        failure = play(exe, root, mode="readonly", readonly=1)
        assert all("LAN save cancelled" in log and "committed seat" not in log for log in failure)
        assert all(p.read_bytes() == expected for p, expected in original.items())
        assert not list(network.glob(".pending-*"))
        # A successful temporary write can still fail at rename time.
        # Leave an unusable destination on the second client, then check
        # that the first restored its old inode, not just identical bytes.
        host = next(p for p in files if "-s1-" in p.name)
        other = next(p for p in files if "-s2-" in p.name)
        before = host.stat()
        backup = other.with_suffix(".old")
        other.rename(backup)
        other.mkdir()
        try:
            failed = play(exe, root, mode="publish-failed")
        finally:
            other.rmdir()
            backup.rename(other)
        assert all("staged seat" in log and "LAN save cancelled" in log and
                   "committed seat" not in log for log in failed)
        assert os.path.samestat(before, host.stat())
        assert not list(network.glob(".pending-*"))
    if listed:
        river = bool(args and "--river" in args[0])
        ids = list_seats(exe, root, files, serial, saved, bundle_env, river=river)
        if river:
            assert all(b'RIVER.MAP' not in content and b'"river":true' in content
                       for content in original.values())
        if args and "--battlefield" in args[0]:
            original_field = Path(args[0][args[0].index("--battlefield") + 1])
            field = original_field.with_name("移动 后.yrm")
            original_field.rename(field)
            assert all(json.dumps(original_field.name).encode() in content and str(root.parent).encode() not in content
                       for content in original.values())
    second = game("load")
    assert all(p.read_bytes() == expected for p, expected in original.items())
    for seat, (text, result) in enumerate(zip(first, second), 1):
        for run in (text, result):
            assert "live LAN names in seat order OK" in run, summary(run)
        assert f"restored seat {seat} at frame {saved}," in result, summary(result)
        if args and "--teams" in args[0]:
            start = args[0].index("--teams") + 1
            teams = " ".join(args[0][start:start + args[1]])  # All seats, including AI.
            assert "ra2: starting teams " + teams in text.splitlines(), summary(text)
            assert "ra2: restored teams " + teams in result.splitlines(), summary(result)
        if args and "--ai-levels" in args[0]:
            for ai, factors in ((3, "level 2, firepower 0.85, build time 1.20"),
                                (4, "level 1, firepower 1.00, build time 1.00")):
                assert f"starting AI seat {ai}, {factors}, credits 30000" in text, summary(text)
                assert f"restored AI seat {ai}, {factors}" in result, summary(result)
        expected, restored = trace(text), trace(result)
        assert min(restored) == saved + 1 and len(restored) > 30, summary(result)
        for tick, row in restored.items():
            assert expected.get(tick) == row, (tick, expected.get(tick), row)
        assert max(restored) == max(expected)
        assert [s for s in text.splitlines() if s.startswith("result ")] == [
            s for s in result.splitlines() if s.startswith("result ")]
        # In the three-player factory exercise F6 coincides with a build order.
        if len(first) == 3 and args[0] == ("--base-battle",):
            assert "waiting for pending orders" in text
        # Include the engine's per-frame checksums, production and credits.
        if args and "--base-battle" in args[0]:
            previous = pairs(text)
            # A final frame can be printed both before and after settlement.
            # Compare both records, in order, without indexing just one by tick.
            def after_save(log):
                return [row for row in log.splitlines() if row.startswith(("pair ", "group "))
                        and int(row.split()[1]) > saved]

            live, resumed = after_save(text), after_save(result)
            assert live and len(live) == len(resumed), (seat, len(live), len(resumed))
            for before, after in zip(live, resumed):
                assert before == after, (seat, before, after)
            if "--strait" in args[0]:
                if follow and seat > 1:
                    assert "ra2: received host settings" in result
                check_strait(text, result, saved, seat)
            if "--starting-units" in args[0]:
                count = int(args[0][args[0].index("--starting-units") + 1])
                check_units(text, result, saved, seat, previous, count, len(first))
            if "--tech-sites" in args[0]:
                assert all("3 neutral tech sites" in log for log in (text, result))
            if args[0] == ALLY:
                check_ally(text, result, saved, seat, previous)
        if args and args[0] == DEFENSES:
            # Both finished orders are still held in their own factories
            # when the host saves. Release the sentry first after restoring.
            assert 280 < saved < 400, saved
            pending = "1 1 0 0 200 0 9640"
            rows = [f"sentry 280 {pending}", f"sentry 400 {pending}",
                    "sentry 450 0 1 1 0 200 20 9640", "sentry 510 0 0 1 1 300 20 9640"]
            for run, wanted in ((text, rows), (result, rows[1:])):
                found = [line for line in run.splitlines() if line.startswith("sentry ")]
                assert found == wanted, (seat, found, wanted)
        print(f"ra2: saved at {saved}, seat {seat}, {len(restored)} resumed frames agree")


def during_exit(exe, root):
    original = play(exe, root, mode="save-exit")
    assert "leaving during save verification" in original[1]
    stamps = set()
    for seat, text in enumerate(original, 1):
        assert f"committed seat {seat}" in text and "LAN save cancelled" not in text, summary(text)
        stamps.add(re.search(rf"staged seat {seat} at (\d+-\d+-\d+)", text)[1])
    stamp, = stamps
    declined = play(exe, root, mode="mixed-start")
    assert all("restored seat" not in text for text in declined)
    continued = play(exe, root, mode="load")
    for seat, text in enumerate(continued, 1):
        assert f"restored seat {seat} at frame {stamp.split('-')[0]}," in text, summary(text)
    print(f"Both peers resumed {stamp} after leaving during the last confirmation")


def repeated(exe, root, *, reconnect=None, serial=False):
    def connect(mode, **kwargs):
        if not serial:
            return play(exe, root, mode=mode, **kwargs)
        with Cable() as cable:
            result = play(exe, root, mode=mode, cable=cable, **kwargs)
            assert min(cable.transferred) > 0
            return result

    first = connect("record")
    saves = root / "data/ra2-decomp/trials/network"
    prefix = "serial-" if serial else ""
    seat_two, = saves.glob(prefix + "p2-c0-s2-*.zip")
    original_files = {p: p.read_bytes() for p in saves.glob(prefix + "p2-c0-*.zip")}
    early = original_files[seat_two]
    second = connect("resave")
    previous = [p.with_name("previous-" + p.name) for p in original_files]
    assert len(original_files) == 2
    assert all(p.read_bytes() == old for p, old in zip(previous, original_files.values()))
    assert not list(saves.glob(".pending-*"))
    # Both archives are valid for the same map, seat and rules. A lobby
    # must reject combining one player's old frame with the other's new one.
    later = seat_two.read_bytes()
    seat_two.write_bytes(early)
    declined = connect("mixed-frames")
    assert all("restored seat" not in log for log in declined)
    seat_two.write_bytes(later)
    third = connect("reload")
    # The guest no longer has the latest save. Both players can explicitly
    # choose the previous frame without changing the host's latest archive.
    if reconnect:
        reconnect()
    seat_two.unlink()
    remaining = {p: p.read_bytes() for p in saves.glob("*.zip")}
    assert len(remaining) == 3
    frame = int(re.search(r"staged seat 1 at (\d+)-", first[0])[1])
    ids = list_seats(exe, root, previous, serial, frame, None, previous=True)
    recovered = connect("previous", ids=ids)
    assert {p: p.read_bytes() for p in saves.glob("*.zip")} == remaining
    for seat, (start, middle, end, old) in enumerate(zip(first, second, third, recovered), 1):
        assert (root / str(seat) / "trial.rec").stat().st_size > 0
        stamps = [int(re.search(rf"staged seat {seat} at (\d+)-", log)[1]) for log in (start, middle)]
        assert 0 < stamps[0] < stamps[1]
        original = trace(start)
        for tick, part in ((stamps[0], middle), (stamps[1], end), (stamps[0], old)):
            assert f"restored seat {seat} at frame {tick}," in part
            assert trace(part) == {n: row for n, row in original.items() if n > tick}
        print(f"ra2: seat {seat} restored at frames {stamps}, recovered {len(trace(old))} steps from previous")


if __name__ == "__main__":
    with TemporaryDirectory() as path:
        command = Path(sys.argv[1]).resolve()
        folder = Path(path)
        if sys.argv[2:] == ["defenses"]:
            match(command, folder / "defenses", DEFENSES)
        elif sys.argv[2:] == ["units"]:
            match(command, folder / "units", UNITS)
        elif sys.argv[2:] in (["strait"], ["serial_strait"]):
            serial = sys.argv[2] == "serial_strait"
            match(command, folder / "strait", ("--base-battle", "--strait"),
                  serial=serial, listed=serial, follow=not serial)
        elif sys.argv[2:] in (["river"], ["serial_river"]):
            serial = sys.argv[2] == "serial_river"
            match(command, folder / "river", ("--base-battle", "--river", "--starts", "2", "1"),
                  serial=serial, listed=True, follow=not serial)
        elif sys.argv[2:] in (["sites"], ["serial_sites"]):
            from trial_sites_test import field, theater
            theater(folder, art=True)
            board = folder / "港湾 民用.yrm"
            serial = sys.argv[2] == "serial_sites"
            players = 2 if serial else 3
            data = field()
            if not serial:
                data = data.replace(b"NumberStartingPoints=2", b"NumberStartingPoints=3")
                data = data.replace(b"[Waypoints]", b"Waypoint3=44,80\n[Waypoints]")
                data = data.replace(b"1=80080\n", b"1=80080\n2=80044\n")
            board.write_bytes(data)
            opts = ("--base-battle", "--battlefield", str(board), "--engineers", "--tech-sites",
                    "--starting-units", "5", "--starts", *map(str, range(players, 0, -1)))
            if not serial:
                opts += ("--teams", "2", "2", "1")
            match(command, folder / "sites", opts, players, serial=serial, listed=serial, follow=not serial)
        elif sys.argv[2:] == ["ally"]:
            match(command, folder / "ally", ALLY, 4)
        elif sys.argv[2:] == ["group"]:
            match(command, folder / "pending", ("--base-battle",), 3)
            match(command, folder / "group", ("--base-battle",), 4)
        elif sys.argv[2:] == ["serial"]:
            direct = folder / "direct"
            play(command, direct, mode="udp")
            saves = direct / "data/ra2-decomp/trials/network"
            first = {p: p.stat() for p in saves.glob("p2-c0-*.zip")}
            assert len(first) == 2
            match(command, direct, serial=True, listed=True)
            repeated(command, folder / "cable-recovery", serial=True)
            assert all(os.path.samestat(stat, p.stat()) for p, stat in first.items())
        elif sys.argv[2:] == ["list"]:
            from base_map_test import eight_starts
            field = folder / "联机 八人.yrm"
            field.write_bytes(eight_starts())
            match(command, folder / "list", ("--base-battle", "--teams", "4", "4", "3", "3",
                  "--credits", "15000", "--difficulty", "easy", "--ai-levels", "default", "normal",
                  "--battlefield", str(field),
                  "--starts", "8", "6", "4", "2"), 4, 2, listed=True)
        elif sys.argv[2:] == ["exit"]:
            during_exit(command, folder / "exit")
        elif sys.argv[2:] == ["repeated"]:
            repeated(command, folder / "repeat")
        else:
            match(command, folder / "scout")
            match(command, folder / "bases", ("--base-battle", "--fog"))
