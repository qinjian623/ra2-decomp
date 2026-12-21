#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the native scout game with an independent map and a map package."""
import os
from pathlib import Path
from struct import pack
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from bootstrap_test import archive  # noqa: E402
from landscape_test import terrain  # noqa: E402
from lan_view_test import play  # noqa: E402
from map_view_test import block  # noqa: E402
from skirmish_map import terrain as terrain_section  # noqa: E402


def field():
    # High ground on both sides of the field. At level 7 the default
    # sight bonus exceeds the range of the original signed char field.
    meta, _, _, overlays, details = terrain()
    body = bytearray()
    for x in range(4, 40):
        for y in range(4, 40):
            if 26 <= x+y <= 60 and abs(x-y) < 22:
                height = 7 if x < 18 else 6
                body.extend(pack("<HHIBBB", x, y, x // 7, 0, height, 0))
    body.extend(bytes(4))
    packed = b"".join(block(body[i:i+8192]) for i in range(0, len(body), 8192))
    return meta + terrain_section(packed) + overlays + details


def check(exe, root):
    script = Path(__file__).resolve().with_name("mission_test.py")
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
               SDL_AUDIO_DRIVER="dummy", RA2_CONFIG_READONLY="1")
    loose = root / "High ground.yrm"
    data = field()
    loose.write_bytes(data)
    package = root / "Hill.yro"
    package.write_bytes(archive({"HILL.PKT": b"[MultiMaps]\r\n1=Ridge\r\n", "RIDGE.MAP": data}))

    def run(name, expected, *args, valid=False):
        cmd = [sys.executable, script, "--interactive", exe, "--self-test", "--skirmish", "--battlefield", name, *args]
        p = subprocess.run(cmd, cwd=root, capture_output=True, text=True, timeout=75, env=env)
        output = p.stdout + p.stderr
        if (p.returncode != (0 if valid else 2) or expected not in output or
                "Sanitizer" in output or "runtime error:" in output or "Traceback" in output):
            raise AssertionError(f"{cmd} returned {p.returncode}\n{output[-1800:]}")
        if valid:
            if "orders, save, load and result OK" not in output:
                raise AssertionError(output)
            print(output, end="")

    run(loose.name, "starts (22, 20), (13, 18)", "--starts", "2", "1", valid=True)
    run(package.name + ":Ridge.map", "starts (13, 18), (22, 20)", valid=True)
    run(package.name, "starting points must be different", "--starts", "1", "1")
    run(loose, "numbered 1 to 2", "--starts", "1", "3")
    run(loose, "numbered 1 to 2", "--starts", "-1", "2")
    bad = root / "bad.map"
    bad.write_bytes(data.split(b"[IsoMapPack5]")[0])
    run(bad.name, "IsoMapPack5")
    # The player who uses a loose file can connect to the same map in a package.
    play(exe, root, (loose, package))
    assert loose.read_bytes() == data


if __name__ == "__main__":
    with TemporaryDirectory(prefix="scout map ") as folder:
        check(Path(sys.argv[1]).resolve(strict=True), Path(folder))
