#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the i386 entry point and the real game data readers in a scratch directory."""
import os
from pathlib import Path
from struct import pack
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from preview_test import mix, mix_id  # noqa: E402


def archive(files):
    # Binary_Search in src/mixfile.cpp compares signed 32-bit CRCs.
    items = sorted(files.items(), key=lambda item: mix_id(item[0]) ^ 0x80000000)
    return mix(dict(items))


def csf():
    data = pack("<6I", 0x43534620, 3, 2, 2, 0, 9)
    for key, value in [(b"HELLO", "Hello"), (b"GUI:ExitGame", "退出")]:
        text = value.encode("utf-16le")
        data += pack("<3I", 0x4C424C20, 1, len(key)) + key
        data += pack("<2I", 0x53545220, len(text) // 2) + bytes(c ^ 255 for c in text)
    return data


def check(program, root):
    env = dict(os.environ, RA2_CONFIG_READONLY="1", XDG_CONFIG_HOME=str(root / "config"),
               SDL_AUDIO_DRIVER="dummy", SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")

    def run(status, part, *args):
        p = subprocess.run([program, "--game-dir", root, *args], cwd=root, env=env,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=8)
        if p.returncode != status or part not in p.stdout:
            raise AssertionError(f"{args!r} status {p.returncode}, expected {status} and {part!r}\n{p.stdout}")

    run(2, "original launcher not detected", "--")
    run(1, "RA2MD.MIX: not found", "--check-data")
    run(64, "Usage: ra2", "--self-test", "--check-data")
    run(64, "Usage: ra2", "--display-test", "--terrain")
    run(64, "Usage: ra2", "--terrain", "--map", "example.yrm")
    run(64, "Usage: ra2", "--movie", "movie.bik", "--check-data")
    run(64, "Usage: ra2", "--movie")
    run(64, "Usage: ra2", "--self-test", "--", "arg")
    if list(root.iterdir()):
        raise AssertionError("checking a missing game modified the directory")
    ini = b"[General]\r\nSample=42\r\n"
    simple = archive({"DEMO.TXT": b"demo"})
    (root / "Langmd.mix").write_bytes(archive({"RA2MD.CSF": csf()}))
    (root / "language.mix").write_bytes(simple)
    (root / "RA2MD.mix").write_bytes(archive({
        "CACHEMD.MIX": simple, "CONQMD.MIX": simple, "GENERMD.MIX": simple,
        "LOCALMD.MIX": archive({"RULESMD.INI": ini, "ARTMD.INI": ini, "AIMD.INI": ini})}))
    (root / "ra2.mix").write_bytes(archive({"CACHE.MIX": simple, "LOCAL.MIX": simple}))
    before = {file: file.read_bytes() for file in root.iterdir()}
    run(0, "2 labels loaded by StringTable", "--check-data")
    if before != {file: file.read_bytes() for file in root.iterdir()}:
        raise AssertionError("data inspection changed a file")
    (root / "RULESMD.ini").write_bytes(b"broken")
    run(1, "missing INI section", "--check-data")
    (root / "RULESMD.ini").unlink()
    for data, message in [(csf()[:-1], "truncated CSF"), (b"bad!", "bad CSF signature"),
                          (csf()[:32]+pack("<I", 9999)+csf()[36:], "invalid CSF label"),
                          (csf()[:28]+bytes(4)+csf()[32:], "invalid CSF label")]:
        (root / "ra2md.csf").write_bytes(data)
        run(1, message, "--check-data")
    (root / "ra2md.csf").unlink()
    (root / "ra2.mix").write_bytes(simple[:-1])
    run(1, "Truncated MIX", "--check-data")
    (root / "ra2.mix").write_bytes(pack("<I", 2 << 16))
    run(1, "Encrypted MIX", "--check-data")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="ra2 game ") as folder:
        check(Path(sys.argv[1]).resolve(strict=True), Path(folder))
