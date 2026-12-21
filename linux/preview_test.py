#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the installed CLI with generated assets. No game files or display required."""
import argparse
import base64
import os
from pathlib import Path
from struct import pack
import subprocess
import tempfile
import zlib


def mix_id(name):
    raw = name.upper().encode("ascii")
    tail = len(raw) % 4
    if tail:
        raw += bytes([tail]) + raw[-tail:][:1] * (3 - tail)
    return zlib.crc32(raw)


def mix(files, *, old=False):
    directory = bytearray()
    payload = bytearray()
    for name, data in files.items():
        directory += pack("<III", mix_id(name), len(payload), len(data))
        payload += data
    prefix = b"" if old else bytes(4)
    return prefix + pack("<HI", len(files), len(payload)) + directory + payload


def sprite():
    # A raw frame and two compressed rows at different offsets on the same canvas.
    raw = bytes([1, 2, 3])
    first, second = bytes([1, 0, 2, 2]), bytes([0, 1, 2, 3, 4])
    encoded = b"".join(pack("<H", len(row) + 2) + row for row in (first, second))
    start = 8 + 2 * 24
    return (pack("<4H", 0, 5, 3, 2)
            + pack("<4HB11xI", 1, 1, 3, 1, 0, start)
            + pack("<4HB11xI", 0, 1, 4, 2, 3, start + len(raw))
            + raw + encoded)


def map_file():
    # A single LZO1X literal run followed by the end marker.
    rgb = bytes(range(18))
    block = bytes([17 + len(rgb)]) + rgb + b"\x11\0\0"
    body = base64.b64encode(pack("<HH", len(block), len(rgb)) + block)
    return (b"[Preview]\r\nSize=0,0,3,2\r\n[PreviewPack]\r\n1=" + body[:9]
            + b"\r\n2=" + body[9:] + b"\r\n")


def exercise(program, folder):
    env = {**os.environ, "SDL_VIDEO_DRIVER": "dummy", "SDL_RENDER_DRIVER": "software"}

    def check(*args, dimensions=None, error=None, status=0):
        result = subprocess.run([program, "--test", *args], cwd=folder, env=env,
                                capture_output=True, text=True, timeout=5)
        expected = f"dummy {dimensions}\n" if dimensions else ""
        if (result.returncode != status or result.stdout != expected
                or (error and error not in result.stderr)):
            raise AssertionError(f"{args!r} returned {result.returncode}, expected {status}, "
                                 f"stdout={result.stdout!r}, stderr={result.stderr!r}")

    shp, pal, preview = sprite(), bytes(range(64)) * 12, map_file()
    inner = mix({"unit.shp": shp, "colors.pal": pal, "demo.yrm": preview}, old=True)
    outer = mix({"inner.mix": inner, "short.mix": inner[:-1], "colors.pal": pal})
    for name, data in {
        "demo.shp": shp,
        "demo.pal": pal,
        "demo.yrm": preview,
        "Local Mix.MIX": outer,
        "bad.mix": outer[:12],
        "bad.shp": shp[:-1],
        "bad.pal": bytes([64]) + pal[1:],
        "bad.yrm": preview.replace(b"1=", b"1=!"),
        "empty.pal": b"",
    }.items():
        (folder / name).write_bytes(data)

    # Reject unsupported input before allocating a frame or waiting on a pipe.
    with (folder / "large.shp").open("wb") as file:
        file.truncate(64 * 1024 * 1024 + 1)
    os.mkfifo(folder / "pipe.shp")
    nested = "Local Mix.MIX:InNeR.MiX:"
    check(dimensions="320x200")
    check("demo.shp", "demo.pal", dimensions="5x3")
    check("demo.shp", "demo.pal", "1", dimensions="5x3")
    check(nested + "UNIT.SHP", nested + "colors.pal", "1", dimensions="5x3")
    check(nested + "unit.shp", "Local Mix.MIX:colors.pal", dimensions="5x3")
    check("--map", "demo.yrm", dimensions="3x2")
    check("--map", nested + "DEMO.yrm", dimensions="3x2")
    # A truncated second frame must not prevent loading the first.
    check("bad.shp", "demo.pal", "0", dimensions="5x3")
    for args, message in [
        (("missing.shp", "demo.pal"), "Cannot open"),
        (("demo.shp", "empty.pal"), "Invalid asset size"),
        (("large.shp", "demo.pal"), "Invalid asset size"),
        (("pipe.shp", "demo.pal"), "Cannot open"),
        ((".", "demo.pal"), "Cannot open"),
        (("demo.shp", "bad.pal"), "six-bit RGB palette"),
        (("bad.shp", "demo.pal", "1"), "Truncated SHP row"),
        (("demo.shp", "demo.pal", "2"), "frame index"),
        (("demo.shp", "demo.pal", "1x"), "Invalid frame number"),
        (("demo.shp", "demo.pal", "-1"), "Invalid frame number"),
        (("demo.shp", "demo.pal", "4294967296"), "Invalid frame number"),
        (("bad.mix:unit.shp", "demo.pal"), "Truncated MIX"),
        ((nested + "missing.shp", "demo.pal"), "MIX entry not found"),
        (("--map", "Local Mix.MIX:short.mix:demo.yrm"), "Truncated MIX payload"),
        (("--map", "bad.yrm"), "PreviewPack"),
        (("--map", "demo.pal"), "Preview Size"),
    ]:
        check(*args, error=message, status=1)
    for args in [("--map",), ("demo.shp",), ("--map", "demo.yrm", "extra")]:
        check(*args, error="Usage:", status=2)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("preview", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="ra2 preview ") as directory:
        exercise(args.preview.resolve(strict=True), Path(directory))
