#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Read captures made with F11 in a mission and I and Alt+I while paused."""
import os
from pathlib import Path
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory


def inspect(path, width, height, *, samples=None):
    assert path.stat().st_mode & 0o077 == 0
    data = path.read_bytes()
    assert struct.unpack_from("<4B4H", data) == (10, 5, 1, 8, 0, 0, width - 1, height - 1)
    assert struct.unpack_from("<BH", data, 65) == (3, width)
    # Decode all three RLE planes, verifying the field and the sidebar.
    offset = 128
    left, right = set(), set()
    field = bytearray()
    for y in range(height):
        for _ in range(3):
            row = bytearray()
            while len(row) < width:
                b = data[offset]
                offset += 1
                if b >= 0xc0:
                    assert b & 63
                    row.extend(bytes([data[offset]]) * (b & 63))
                    offset += 1
                else:
                    row.append(b)
            assert len(row) == width
            field.extend(row[:-168])
            left.update(row[:-168])
            right.update(row[-168:])
            if samples:
                for (x, line), channels in samples.items():
                    if y == line:
                        channels.append(row[x])
    assert data[offset:] == b"\x0c" and min(len(left), len(right)) > 8
    return bytes(field)


def exercise(game, root):
    data = root / "用户 数据"
    shots = data / "ra2-decomp/screenshots"
    shots.mkdir(parents=True)
    original = shots / "SCRN0000.pcx"
    original.write_bytes(b"keep")
    env = dict(os.environ, HOME=str(root), XDG_DATA_HOME=str(data), XDG_CONFIG_HOME=str(root / "config"),
               SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy",
               RA2_TEST_SCREENSHOT="1")
    for count, readonly in enumerate((True, False)):
        env["RA2_CONFIG_READONLY"] = str(int(readonly))
        subprocess.run([game, "--mission-test", "--example", "training", "--resolution", "1280x720",
                        "--language", "zh", "--self-test"], cwd=root, env=env, timeout=40, check=True)
        assert len(list(shots.iterdir())) == count * 3 + 1
        assert original.read_bytes() == b"keep" and not list(root.glob("*.pcx"))
    active, paused, modified = (shots / f"SCRN{n:04d}.pcx" for n in (1, 2, 3))
    for path in (active, paused, modified):
        inspect(path, 1280, 720)
    assert active.read_bytes() != paused.read_bytes()
    result = subprocess.check_output([game, "--image", active, "--self-test"],
                                     cwd=root, env=env, timeout=25, text=True)
    assert "PCX 1280x720, frames 1, colors embedded" in result, result[-500:]
    print("F11, I and Alt+I, one capture per press, read-only and existing files preserved")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 captures ") as directory:
        exercise(Path(sys.argv[1]).resolve(strict=True), Path(directory))
