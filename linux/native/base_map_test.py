#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the base battle on generated elevated maps and inside a map package."""
import os
from pathlib import Path
from struct import pack
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from bootstrap_test import archive  # noqa: E402
from base_map import plan  # noqa: E402
from lan_view_test import play as play_pair  # noqa: E402
from map_view_test import block, make_map  # noqa: E402
from scout_map_test import field  # noqa: E402
from skirmish_map import terrain  # noqa: E402


def plateau(drop=1, diagonal=False):
    # Two high plateaus connected by a slope. A 3-level cliff instead of
    # the slope must be rejected, since neither team can cross it.
    data = make_map(21, 17) + b"""
[Map]
Size=0,0,64,60
LocalSize=2,2,60,56
Theater=TEMPERATE
[Header]
NumberStartingPoints=2
Waypoint1=44,44
Waypoint2=80,80
[Waypoints]
0=44044
1=80080
"""
    cells = bytearray()
    for x in range(1, 125):
        for y in range(1, 125):
            if 65 <= x + y <= 184 and abs(x - y) < 64:
                z = 14 if x < 54 else 14 - drop
                if diagonal:
                    # Two flat quadrants touch only at their inner corners.
                    z = 10 if (x < 62) == (y < 62) else 14
                cells += pack("<HHIBBB", x, y, 1, 0, z, 0)
    cells += bytes(4)
    return data + terrain(b"".join(block(cells[i:i+8192]) for i in range(0, len(cells), 8192)))


def four_corners():
    return (plateau().replace(b"NumberStartingPoints=2", b"NumberStartingPoints=4")
            .replace(b"[Waypoints]", b"Waypoint3=44,80\nWaypoint4=80,44\n[Waypoints]")
            .replace(b"1=80080\n", b"1=80080\n2=80044\n3=44080\n"))


def eight_starts():
    return (four_corners().replace(b"NumberStartingPoints=4", b"NumberStartingPoints=8")
            .replace(b"[Waypoints]", b"Waypoint5=62,32\nWaypoint6=32,62\n"
                                     b"Waypoint7=92,62\nWaypoint8=62,92\n[Waypoints]")
            .replace(b"3=44080\n", b"3=44080\n4=32062\n5=62032\n6=62092\n7=92062\n"))


def check_starting_islands():
    # Two islands with a one-cell-wide spit reaching from the west to x=59.
    # The nearest 3x3 yard is across the channel at x=62, not at x=53.
    tip, east = (59, 57), (78, 70)
    peak, islet = (70, 55), (57, 70)
    tiles = []
    for x in range(38, 88):
        for y in range(43, 80):
            land = x <= 54 or x >= 61 or (y == 57 and x <= 59) or (x, y) == islet
            flags = 7 if land else 1
            if (x, y) == tip:
                flags = 5  # Walkable slope without a foundation.
            tiles.append((x, y, 4 if (x, y) == peak else 0, flags))

    def choose(first, air=False):
        return plan((64, 60, 0, 2, 2, 60, 56), tiles, (first, east), {}, {}, air)

    sites, deposits, _, regions = choose(tip, air=True)
    assert regions == 2 and sites[0][0] <= 53 and sites[1][0] >= 62, sites
    assert any(x <= 54 for x, y in deposits) and any(x >= 61 for x, y in deposits)
    for first, air, reason in ((tip, False, "no land route"), (islet, True, "isolated starting cell")):
        try:
            choose(first, air)
        except ValueError as error:
            assert reason in str(error), error
        else:
            raise AssertionError(f"expected {reason} for {first}")
    # Water and the single-cell peak still use the nearest foundation.
    for first in ((60, 57), peak):
        sites, _, _, regions = choose(first)
        assert regions == 1 and all(x >= 62 for x, y in sites), sites


def check(exe, root):
    check_starting_islands()
    script = Path(__file__).resolve().with_name("mission_test.py")
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy",
               XDG_CONFIG_HOME=str(root / "config"), RA2_CONFIG_READONLY="1")
    loose = root / "High ground.yrm"
    loose.write_bytes(field())
    archive_file = root / "Plateau.yro"
    archive_file.write_bytes(archive({"PLATEAU.PKT": b"[MultiMaps]\r\n1=Ridge\r\n", "RIDGE.MAP": plateau()}))
    cliff = root / "Cliff.map"
    cliff.write_bytes(plateau(3))
    corners = root / "四角高原.yrm"
    corners.write_bytes(four_corners())
    diagonal = root / "Corner.map"
    diagonal.write_bytes(plateau(diagonal=True))
    full = root / "八方高原.yrm"
    full.write_bytes(eight_starts())
    before = {path: path.read_bytes() for path in (loose, archive_file, cliff, corners, full, diagonal)}

    def play(name, expected, *args, valid=False):
        cmd = [sys.executable, script, "--interactive", exe, "--self-test", "--base-battle",
               "--battlefield", name, *args]
        proc = subprocess.run(cmd, cwd=root, env=env, timeout=145, text=True,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        output = proc.stdout
        if (proc.returncode != (0 if valid else 2) or expected not in output or
                any(s in output for s in ("runtime error:", "Sanitizer", "Traceback"))):
            raise AssertionError(f"{cmd} returned {proc.returncode}\n{output[-1800:]}")
        if valid:
            print(output, end="")

    play(loose.name, "starts (13, 18), (22, 20), yards (16, 22), (26, 20)", valid=True)
    play(loose.name, "starts (22, 20), (13, 18), yards (26, 20), (16, 22)", "--starts", "2", "1", valid=True)
    play(archive_file.name + ":Ridge.map", "yards (44, 44), (80, 80)", valid=True)
    play(diagonal.name, "mining and AI attack OK", valid=True)
    play(cliff.name, "no land route between starting points")
    play(cliff.name, "2 separate land areas, aircraft enabled", "--air-support", "--fog", "--engine-sidebar",
         valid=True)
    play(loose.name, "starting points must be different", "--starts", "2", "2")
    play(loose.name, "numbered 1 to 2", "--starts", "1", "3")
    play(loose.name, "choose 3 starts numbered 1 to 2", "--players", "3")
    play(corners.name, "--starts needs 3 numbers", "--players", "3", "--starts", "4", "1")
    play(corners.name, "starting points must be different", "--players", "4", "--starts", "4", "1", "3", "4")
    play(corners.name, "--computers requires", "--players", "4", "--computers", "2")
    play(corners.name, "--computers must leave", "--host", "--players", "4", "--computers", "3")
    play(corners.name, "joining seat numbered 2 to 2", "--join", "--players", "4", "--computers", "2", "--seat", "3")
    play(corners.name, "--seat requires", "--players", "4", "--seat", "2")
    play(corners.name, "starts (80, 44), (44, 44), (80, 80)", "--players", "3", "--starts", "4", "1", "2",
         "--side", "blue", "--engine-sidebar", "--resolution", "1600x900", valid=True)
    play(corners.name, "choose 8 starts numbered 1 to 4", "--players", "8")
    play(full.name, "starting points must be different", "--players", "8", "--starts",
         "8", "7", "6", "5", "4", "3", "2", "8")
    play(full.name, "starts (62, 92), (92, 62), (32, 62), (62, 32)", "--players", "8", "--starts",
         "8", "7", "6", "5", "4", "3", "2", "1", "--teams", "1", "2", "1", "2", "1", "2", "1", "2",
         "--engine-sidebar", valid=True)
    assert all(path.read_bytes() == contents for path, contents in before.items())


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 base field ") as directory:
        exe, root = Path(sys.argv[1]).resolve(strict=True), Path(directory)
        if sys.argv[2:] in (["--lan"], ["--lan-air"]):
            air = sys.argv[2] == "--lan-air"
            loose, package = root / "High ground.yrm", root / "Plateau.yro"
            loose.write_bytes(plateau(3 if air else 1))
            package.write_bytes(archive({"RIDGE.MAP": loose.read_bytes()}))
            play_pair(exe, root, (loose, str(package) + ":ridge.map"), bases=True,
                      air=air, sight="--fog" if air else None)
        else:
            check(exe, root)
