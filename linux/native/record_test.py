#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the original game loop with a generated mission and a fresh process per mode."""
import struct
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from mission_test import fixtures  # noqa: E402


def run(exe, root, mode, rejected=None):
    proc = subprocess.run([exe, f"--{mode}-mission"], cwd=root, text=True,
                          capture_output=True, timeout=50)
    output = proc.stdout + proc.stderr
    expected = rejected or "Finished 300 frames"
    if (proc.returncode != (2 if rejected else 0) or expected not in proc.stdout
            or "Sanitizer" in output or "runtime error:" in output):
        raise AssertionError(f"{mode} returned {proc.returncode}, expected {expected}\n{output[-2600:]}")
    lines = [line for line in proc.stdout.splitlines() if line.startswith("frame ")]
    if not rejected and len(lines) != 300:
        raise AssertionError(f"{mode} produced {len(lines)} frames")
    return lines, proc.stdout


def inspect_stream(data, frames, layout):
    # Original stream layout: camera, selection count and sum, target IDs,
    # team fields, followed by a count and that many packed EventClass records.
    offset, event_size = layout
    starts = []
    orders = []
    for cycle, frame in enumerate(frames):
        starts.append(offset)
        x, y, count, total = struct.unpack_from("<iiiI", data, offset)
        assert 0 <= count <= 1
        fields = frame.split()
        assert (int(fields[1]), int(fields[3]), int(fields[4])) == (cycle + 1, x, y)
        assert int(fields[9]) == count
        offset += 16
        selected = struct.unpack_from(f"<{count}i", data, offset)
        assert tuple(map(int, fields[10:10 + count])) == selected and sum(selected) & 0xffffffff == total
        offset += 4 * count
        _, _, events = struct.unpack_from("<iii", data, offset)
        offset += 12
        assert events == fields.count("event")
        if events:
            orders.append((cycle, offset))
            assert events == 1 and "order" in fields
        offset += events * event_size
    assert offset == len(data) and [cycle for cycle, _ in orders] == [10, 160]
    assert frames[0].split()[3:5] != frames[48].split()[3:5]
    assert frames[0].split()[3:5] == frames[106].split()[3:5]
    assert [int(frames[i].split()[9]) for i in (0, 9, 149, 159)] == [0, 1, 0, 1]
    assert frames[0].count(" unit ") == 2 and frames[-1].count(" unit ") == 1
    return starts, orders[0][1]


def check(exe, root):
    direct, recording, playback = (root / name for name in ("direct", "recording", "playback"))
    for path in direct, recording, playback:
        path.mkdir()
        fixtures(path)

    normal, _ = run(exe, direct, "continuous")
    recorded, output = run(exe, recording, "record")
    layout = next(tuple(map(int, line.split()[1:])) for line in output.splitlines()
                  if line.startswith("layout "))
    data = (recording / "RECORD.BIN").read_bytes()
    starts, command = inspect_stream(data, recorded, layout)
    # Transfer only RECORD.BIN. In particular, no scenario autosaves are copied.
    path = playback / "RECORD.BIN"
    path.write_bytes(data)
    replayed, _ = run(exe, playback, "play")
    assert data == path.read_bytes(), "playback changed RECORD.BIN"
    for a, b, c in zip(normal, recorded, replayed):
        if a != b or a != c:
            raise AssertionError(f"Direct, recording, playback diverged\n{a}\n{b}\n{c}")
    print("300 RECORD.BIN frames match continuous play, including camera, selection, orders, HP and RNG")

    for truncated, reason in (
        (data[:layout[0] - 1], "Invalid recording header"),
        (data[:starts[4] + 18], "Playback stopped before completing frame 4"),
        (data[:command + 3], "Playback stopped before completing frame 10"),
        (data[:command - 4] + struct.pack("<i", -1), "Playback stopped before completing frame 10"),
        (data[:-1], "Playback stopped before completing frame 299"),
    ):
        path.write_bytes(truncated)
        run(exe, playback, "play", reason)
        assert path.read_bytes() == truncated
    print("Incomplete headers, selection data and command records stop playback")


if __name__ == "__main__":
    with TemporaryDirectory() as directory:
        check(Path(sys.argv[1]).resolve(), Path(directory))
