#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a barracks, cut the crossing and send an engineer to the hut."""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from trial_terrain_test import theater  # noqa: E402


def small_bridge(vertical, high, *, wood=False, pier=None):
    from trial_bridge_test import make_bridge
    from trial_high_bridge_test import make_field
    field = make_field(vertical, "water", wood=wood, pier=pier) if high else make_bridge(vertical, False)

    def spot(i, j):
        return (j, i) if vertical else (i, j)

    # Keep the scout, the hut and midspan in the initial camera view.
    x, y = spot(49, 54)
    field = field.replace(b"Waypoint1=44,44", f"Waypoint1={x},{y}".encode())
    field = field.replace(b"0=44044", f"0={y*1000+x}".encode())
    # Only the first record may become a workshop. Ignore duplicates,
    # player buildings, remote sites, the deck and unrelated decorations.
    x, y = (51, 53 if wood else 54) if high else (52, 55)
    entries = ["[Structures]"]
    for i, (owner, kind, x, y) in enumerate((
            ("Neutral", "cabhut", x, y), ("Neutral", "CABHUT", x, y),
            ("TeamA", "CABHUT", 52, 56), ("Neutral", "CABHUT", 44, 44),
            ("Neutral", "CABHUT", 54, 57), ("Neutral", "CABHUT1", 52, 58))):
        x, y = spot(x, y)
        entries.append(f"{i}={owner},{kind},256,{x},{y},0,None,0,0,1,0,0,None,None,None,0,0")
    return field + ("\n" + "\n".join(entries) + "\n").encode("ascii")


def check(exe, root, *, piers=False):
    theater(root)
    env = {k: v for k, v in os.environ.items() if not k.startswith("RA2_TEST_")}
    env.update(SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
               HOME=str(root), XDG_DATA_HOME=str(root/"data"), XDG_CONFIG_HOME=str(root/"config"),
               RA2_CONFIG_READONLY="1")
    command = [sys.executable, Path(__file__).with_name("mission_test.py").resolve(), "--interactive",
               exe, "--self-test", "--base-battle", "--engineers", "--starting-units", "1"]
    # Strike both before and after the central pier, from the same bank.
    cases = (("low", None), ("high", None), ("wood", None))
    if piers:
        cases = tuple((family, pos) for pos in (55, 58, 60) for family in ("high", "wood"))
    for family, pier in cases:
        high = family != "low"
        for vertical in (False, True):
            case = family + ("y" if vertical else "x") + (str(pier) if pier else "")
            field = root / f"桥梁 {case}.map"
            field.write_bytes(small_bridge(vertical, high, wood=family == "wood", pier=pier))
            args = [*command, "--tech-sites", "--battlefield", field, "--language", "zh" if high else "en"]
            p = subprocess.run(args, cwd=root, env=dict(env, RA2_TEST_HUT=case), stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT, text=True, errors="replace", timeout=85)
            if (p.returncode or "1 bridge repair hut" not in p.stdout or "scout crossed OK" not in p.stdout
                    or any(s in p.stdout for s in ("Sanitizer", "runtime error:", "Traceback"))):
                raise AssertionError(f"{case} failed with {p.returncode}\n{p.stdout[-1400:]}")
            print(f"{case}: aimed at bridge, saved gap, reloaded, repaired and crossed", flush=True)


if __name__ == "__main__":
    with TemporaryDirectory() as directory:
        check(Path(sys.argv[1]).resolve(), Path(directory), piers="--piers" in sys.argv[2:])
