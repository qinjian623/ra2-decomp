#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Cross a low bridge with both orientations, leaving a gap in one run."""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from trial_terrain_test import make_map, theater  # noqa: E402
from trial_overlays import overlay_section  # noqa: E402


def make_bridge(vertical, broken):
    field = make_map("water", vertical)
    types, lanes = bytearray([255]) * 512**2, bytearray(512**2)
    for i in range(54, 62):
        kind = (83 if vertical else 74) + i % 4
        if i == 54:
            kind = 96 if vertical else 92
        if i == 61:
            kind = 98 if vertical else 94
        if i == 57 and broken:
            kind = 101 if vertical else 100
        if vertical:
            kind += 205 - 74  # Also exercise the second bridge family.
        for lane in range(3):
            x, y = (56 + lane, i) if vertical else (i, 56 + lane)
            types[x + y * 512], lanes[x + y * 512] = kind, lane
    return field + overlay_section(b"OverlayPack", types) + overlay_section(b"OverlayDataPack", lanes)


def check(exe, root):
    theater(root)
    script = Path(__file__).resolve().with_name("mission_test.py")
    for vertical in (False, True):
        axis = "y" if vertical else "x"
        env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
                   SDL_AUDIO_DRIVER="dummy", RA2_CONFIG_READONLY="1", RA2_TEST_BRIDGE=axis)
        for broken in (False, True):
            field = root / f"bridge-{axis}-{int(broken)}.map"
            field.write_bytes(make_bridge(vertical, broken))
            for mode in ("--base-battle", "--skirmish"):
                command = [sys.executable, script, "--interactive", exe, mode, "--battlefield", field, "--self-test"]
                result = subprocess.run(command, cwd=root, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                        timeout=125, errors="replace", text=True)
                text = result.stdout
                expected = "no land route" if broken else "OK"
                if (result.returncode != (2 if broken else 0) or expected not in text or
                        f"24 low bridge cells, {3 if broken else 0} broken" not in text or
                        "Sanitizer" in text or "runtime error" in text):
                    raise AssertionError(f"{axis} {mode} expected {expected}, got {result.returncode}\n{text[-2000:]}")
                if not broken and mode == "--base-battle" and "low bridge and water verified" not in text:
                    raise AssertionError(text[-1200:])
                print(f"{axis} {mode}: {expected}", flush=True)


if __name__ == "__main__":
    with TemporaryDirectory() as folder:
        check(Path(sys.argv[1]).resolve(), Path(folder))
