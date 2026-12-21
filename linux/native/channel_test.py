#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the original transport AI, deployment, restoration and LAN orders across separate land masses."""
import os
from pathlib import Path
import re
from struct import pack
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from bootstrap_test import archive  # noqa: E402
from lan_view_test import play  # noqa: E402
from map_view_test import block, make_map  # noqa: E402
from skirmish_map import terrain  # noqa: E402


def channel(a=49, b=56, *, width=48, height=54, bank=False, slope=False, swap=False):
    # A north/south or east/west channel, extending even outside local bounds.
    mid = (a + b) // 2
    x1, y1, x2, y2 = mid - 9, a - 4, mid + 9, b + 4
    if swap:
        x1, y1, x2, y2 = y1, x1, y2, x2
    data = make_map(21, 17) + f"""
[Map]
Size=0,0,{width},{height}
LocalSize=2,2,{width-4},{height-4}
Theater=TEMPERATE
TrialTileSet=1
[Header]
NumberStartingPoints=2
Waypoint1={x1},{y1}
Waypoint2={x2},{y2}
[Waypoints]
0={1000*y1+x1}
1={1000*y2+x2}
""".encode()
    cells = bytearray()
    for x in range(1, width + height + 1):
        for y in range(1, width + height + 1):
            if width < x + y <= width + 2 * height and abs(x - y) < width:
                v = x if swap else y
                surface = 1 if a <= v <= b else (15 if bank and v in (a - 1, b + 1) else 0)
                z = int(slope and v > b) * 4
                cells += pack("<HHIBBB", x, y, surface, 0, z, 0)
    cells += bytes(4)
    return data + terrain(b"".join(block(cells[i:i+8192]) for i in range(0, len(cells), 8192)))



def islands():
    """Four buildable islands separated by a cross-shaped channel."""
    data = make_map(21, 17) + b"""
[Map]
Size=0,0,64,68
LocalSize=2,2,60,64
Theater=TEMPERATE
TrialTileSet=1
[Header]
NumberStartingPoints=4
Waypoint1=60,60
Waypoint2=75,60
Waypoint3=75,75
Waypoint4=60,75
[Waypoints]
0=60060
1=60075
2=75075
3=75060
"""
    cells = bytearray()
    for x in range(1, 133):
        for y in range(1, 133):
            if 64 < x + y <= 200 and abs(x - y) < 64:
                surface = int(64 <= x <= 71 or 64 <= y <= 71)
                cells += pack("<HHIBBB", x, y, surface, 0, 0, 0)
    cells += bytes(4)
    return data + terrain(b"".join(block(cells[i:i+8192]) for i in range(0, len(cells), 8192)))


def check_ferry(exe, root, source):
    script = Path(__file__).resolve().with_name("mission_test.py")
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy",
               XDG_CONFIG_HOME=str(root / "config"), XDG_DATA_HOME=str(root / "data"), RA2_CONFIG_READONLY="1")

    def launch(board, *options, error=None):
        cmd = [sys.executable, script, "--interactive", exe, "--self-test", "--base-battle",
               "--battlefield", board, *options]
        proc = subprocess.run(cmd, cwd=root, env=env, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              timeout=125)
        log = proc.stdout
        if (proc.returncode != (2 if error else 0) or any(s in log for s in ("runtime error:", "Sanitizer", "Traceback"))
                or (error and error not in log)):
            raise AssertionError(f"{cmd} returned {proc.returncode}\n{log[-2000:]}")
        if error:
            return
        assert "2 separate land areas, ferry route enabled" in log
        assert "deployment, refinery, save, load, mining and AI attack OK" in log
        hidden = "--fog" in options or "--shroud" in options
        assert ("F4 shows a coastal base" in log) != hidden
        assert ("local shipyard and ferry ready at the F4 site" in log) != hidden
        man = re.search(r"AI infantry (\d+) boarded ferry \d+ at (\d+),(\d+)", log)
        assert man and man.end() < log.index("AI ferry crossed water") < log.index(f"AI infantry {man[1]} landed")
        attack = re.search(rf"AI landing attack OK, infantry {man[1]} hit building \d+ \((\d+) to (\d+)\)", log)
        assert attack and int(attack[1]) > int(attack[2])
        print(f"{board.name} {man[0]}, {attack[0]}", flush=True)
        return tuple(map(int, man.groups()[1:]))

    launch(source, error="no land route")
    cases = {
        "Cliff.map": channel(slope=True),
        "Narrow.map": channel(50, 52),
        "Crossing.yrm": channel(swap=True),
        "Beach.map": channel(bank=True),
    }
    for name, data in cases.items():
        (root / name).write_bytes(data)
    launch(root / "Cliff.map", "--naval-support", error="no amphibious route")
    launch(root / "Narrow.map", "--naval-support", error="both bases need room for a shipyard")
    launch(root / "Crossing.yrm", "--naval-support", "--starts", "2", "1", "--engine-sidebar",
           "--credits", "5000", "--defenses", "--shields", "--engineers")
    launch(root / "Beach.map", "--naval-support", "--fog")
    # MOVECELL encodes x + 128*y. A successful trip here needs actual waypoints.
    x, y = launch(source, "--naval-support")
    assert x >= 128 and y >= 128, (x, y)
    assert all((root / name).read_bytes() == data for name, data in cases.items())


def check_pair(exe, root, boards):
    play(exe, root, boards, bases=True, navy=True)
    yards = []
    for seat in ("zh", "en"):
        log = (root / seat).read_text()
        match = re.search(r"local dock (\d+),(\d+) for yard (\d+),(\d+)", log)
        assert match
        x, y, a, b = map(int, match.groups())
        assert f"F4 shows a coastal base at ({a}, {b}) and shipyard at ({x}, {y})" in log
        assert max(abs(x - a), abs(y - b)) <= 8
        yards.append((a, b))
    assert yards[0][1] < 149 and yards[1][1] > 156, yards


def main():
    with TemporaryDirectory(prefix="ra2 channel ") as tmp:
        root, exe = Path(tmp), Path(sys.argv[1]).resolve(strict=True)
        loose, packed = root / "双岸 1.map", root / "双岸 2.yro"
        many = "--islands" in sys.argv[2:]
        data = islands() if many else channel(149, 156, width=112, height=177)
        bundle = archive({"LAND.MAP": data})
        loose.write_bytes(data)
        packed.write_bytes(bundle)
        boards = (loose, str(packed) + ":land.map")
        if "--lan" in sys.argv[2:] and many:
            from lan_group_test import match
            match(exe, root, 2, loose, (4, 2, 3, 1), teams=(1, 2, 2, 2),
                  computers=2, navy=True, follow=True)
        elif sys.argv[2:] == ["--lan"]:
            check_pair(exe, root, boards)
        elif "--restore" in sys.argv[2:]:
            import trial_record_test
            import trial_store_test
            trial_store_test.check(exe, root, channel=boards, islands=many)
            trial_record_test.check(exe, root, channel=boards, islands=many)
        else:
            check_ferry(exe, root, loose)
        assert loose.read_bytes() == data and packed.read_bytes() == bundle


if __name__ == "__main__":
    main()
