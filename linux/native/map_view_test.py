#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Test the real CCINIClass, MapPreviewClass and DSurface in the i386 game."""
import argparse
from base64 import b64encode
import os
from pathlib import Path
from struct import pack
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from preview_test import map_file, mix  # noqa: E402


def block(rgb):
    # LZO1X literal commands. Exercise a pixel straddling two 8192-byte blocks.
    if len(rgb) <= 238:
        start = bytes([len(rgb) + 17])
    else:
        zeroes, tail = divmod(len(rgb) - 19, 255)
        start = bytes(1 + zeroes) + bytes([tail + 1])
    body = start + rgb + b"\x11\0\0"
    return pack("<HH", len(body), len(rgb)) + body


def make_map(width, height):
    size = width * height * 3
    rgb = (bytes(range(256)) * ((size + 255) // 256))[:size]
    encoded = b64encode(b"".join(block(rgb[n:n + 8192]) for n in range(0, size, 8192)))
    rows = [str(i + 1).encode() + b" = " + encoded[n:n + 317] + b" ; long line"
            for i, n in enumerate(range(0, len(encoded), 317))]
    return (b"\xef\xbb\xbf[Basic]\r\nName=Test\r\n[PREVIEW]\r\n"
            + f"Size = -1, 3, {width}, {height}\r\n".encode()
            + b"[pREvieWPACK]\r\n" + b"\r\n".join(rows) + b"\r\n[Other]\r\n1=ignored")


def exercise(game, folder):
    env = {**os.environ, "SDL_VIDEO_DRIVER": "dummy", "SDL_RENDER_DRIVER": "software",
           "SDL_AUDIO_DRIVER": "dummy", "RA2_CONFIG_READONLY": "1"}

    def run(name, dimensions=None, error=None):
        result = subprocess.run([game, "--self-test", "--map", name], cwd=folder,
                                env=env, capture_output=True, text=True, timeout=10)
        if error:
            matched = result.returncode == 1 and "ra2: map:" in result.stderr and error in result.stderr
        else:
            expected = f"CCINIClass, MapPreviewClass {dimensions}, DSurface RGB565 800x600"
            matched = (result.returncode == 0 and expected in result.stdout and
                       "KeyboardClass received Escape" in result.stdout)
        if not matched or "AddressSanitizer" in result.stderr:
            raise AssertionError(f"{name} returned {result.returncode}\n{result.stdout}{result.stderr}")

    small = map_file()
    large = make_map(161, 121)
    inner = mix({"embedded.yrm": large}, old=True)
    (folder / "maps.mix").write_bytes(mix({"local.mix": inner, "bad.mix": inner[:-1]}))
    (folder / "small.yrm").write_bytes(small)
    (folder / "large map.yrm").write_bytes(large)
    run("small.yrm", "3x2")
    run("large map.yrm", "161x121")
    run("maps.mix:Local.Mix:EMBEDDED.YRM", "161x121")
    run("maps.mix:bad.mix:embedded.yrm", error="Truncated MIX")
    run("maps.mix:local.mix:missing.yrm", error="MIX entry not found")
    run("absent.yrm", error="cannot open")
    with (folder / "huge.yrm").open("wb") as output:
        output.truncate(64 * 1024 * 1024 + 1)
    run("huge.yrm", error="invalid map file length")
    for data, message in [
        (b"[Basic]\nName=Empty\n", "Preview Size"),
        (small.replace(b"3,2", b"3,0"), "dimensions"),
        (small.replace(b"1=F", b"1=!"), "Base64"),
        (small.replace(b"2=Q", b"3=Q"), "unordered"),
        (b"[Preview]\nSize=0,0,1,1\n[PreviewPack]\n1=" +
         b64encode(pack("<HH", 6, 3) + bytes([17, 4, 0, 17, 0, 0])), "LZO"),
        (make_map(600, 540), "alternate surface"),
    ]:
        (folder / "corrupt.yrm").write_bytes(data)
        run("corrupt.yrm", error=message)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path)
    opts = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="ra2 native map ") as temp:
        exercise(opts.game.resolve(strict=True), Path(temp))
