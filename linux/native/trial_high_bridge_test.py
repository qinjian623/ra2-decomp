#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Drive AI units across and underneath an original-engine high bridge."""
import os
from pathlib import Path
from struct import pack
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from base_map_test import plateau  # noqa: E402
from map_view_test import block
from skirmish_map import terrain
from trial_overlays import overlay_data
from trial_terrain_test import theater


def make_field(vertical, case, *, wood=False, pier=None):
    def at(x, y):
        return (y, x) if vertical else (x, y)

    cells = bytearray()
    for x in range(1, 125):
        for y in range(1, 125):
            if not (65 <= x + y <= 184 and abs(x - y) < 64):
                continue
            # Widen the valley at both ends for two bases in the underpass run.
            valley = 54 <= x <= 61 or (case.startswith("under") and 48 <= x <= 68 and not 49 <= y <= 66)
            if x == pier and 56 <= y <= 58:
                valley = False
            water = valley and case in ("water", "gap", "bad-frame", "detached")
            cells += pack("<HHIBBB", *at(x, y), int(water), 0, 0 if valley else 4, 0)
    cells += bytes(4)
    packed = b"".join(block(cells[i:i + 8192]) for i in range(0, len(cells), 8192))
    field = plateau().split(b"[Header]", 1)[0]
    (x, y), (u, v) = (at(57, 42), at(57, 82)) if case.startswith("under") else ((44, 44), (80, 80))
    field += (f"[Header]\nNumberStartingPoints=2\nWaypoint1={x},{y}\nWaypoint2={u},{v}\n"
              f"[Waypoints]\n0={y*1000+x}\n1={v*1000+u}\n").encode("ascii")
    span, frame = (25, 9) if vertical else (24, 0)
    if wood:
        span = 238 if vertical else 237
    pieces = {at(n, 57): (span, frame) for n in range(54, 62) if n != pier}
    if case in ("gap", "under-gap"):
        del pieces[at(57, 57)]
        pieces[at(56, 57)] = span, 16 if vertical else 8
        pieces[at(58, 57)] = span, 17 if vertical else 7
    elif case == "bad-frame":
        pieces[at(57, 57)] = span, 255
    elif case == "detached":
        del pieces[at(54, 57)]
    return field + terrain(packed) + overlay_data(pieces)


def check(exe, root):
    script = Path(__file__).resolve().with_name("mission_test.py")
    for vertical in (False, True):
        axis = "y" if vertical else "x"
        folder = root / axis
        folder.mkdir()
        for case in ("dry", "water", "under", "under-gap", "gap", "bad-frame", "detached"):
            if case == "water":
                theater(folder)
            field = folder / f"{axis}-{case}.map"
            field.write_bytes(make_field(vertical, case))
            env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
                       SDL_AUDIO_DRIVER="dummy", RA2_CONFIG_READONLY="1", RA2_TEST_HIGH_BRIDGE=axis + case)
            for mode in ("--base-battle", "--skirmish"):
                command = [sys.executable, script, "--interactive", exe, mode, "--battlefield", field, "--self-test"]
                result = subprocess.run(command, cwd=root, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                        timeout=125, errors="replace", text=True)
                text = result.stdout
                invalid = case in ("gap", "bad-frame", "detached")
                expected = "no land route" if invalid else "OK"
                if case == "detached":
                    expected = "missing high bridge head"
                if (result.returncode != (2 if invalid else 0) or expected not in text or
                        f"{7 if invalid or case == 'under-gap' else 8} high bridge spans" not in text or
                        "Sanitizer" in text or "runtime error" in text):
                    raise AssertionError(f"{axis} {case} {mode} expected {expected}, got {result.returncode}\n{text[-1800:]}")
                if mode == "--base-battle" and not invalid:
                    direction = "under" if case.startswith("under") else "over"
                    if ("high bridge and valley verified" not in text or
                            f"vehicle crossed {direction} the bridge" not in text):
                        raise AssertionError(text[-1500:])
                print(f"{axis} {case} {mode}: {expected}", flush=True)


if __name__ == "__main__":
    with TemporaryDirectory() as folder:
        check(Path(sys.argv[1]).resolve(), Path(folder))
