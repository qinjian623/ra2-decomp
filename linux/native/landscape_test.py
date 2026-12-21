#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise original map, scenario, archive and overlay readers without installed game data."""
import os
import subprocess
import sys
from base64 import b64encode
from pathlib import Path
from struct import pack
from tempfile import TemporaryDirectory
from zipfile import ZipFile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "map" / "tiles"))
from tiles_test import make_data  # noqa: E402
from map_view_test import block, make_map  # noqa: E402
from startup_test import archive  # noqa: E402


def overlay(fill, marker):
    def repeat(n, value):
        return pack("<BHB", 0xfe, n, value)

    chunks = []
    index = 18 * 512 + 13
    for start in range(0, 512**2, 8192):
        if start <= index < start + 8192:
            offset = index - start
            part = repeat(offset, fill) + bytes([0x81, marker]) + repeat(8191 - offset, fill)
        else:
            part = repeat(8192, fill)
        chunks.append(pack("<HH", len(part) + 1, 8192) + part + b"\x80")
    return b64encode(b"".join(chunks))


def terrain():
    meta = (make_map(21, 17) + b"\r\n[Map]\r\nSize=0,0,24,20\r\nLocalSize=2,2,20,12\r\n"
            b"Theater=TEMPERATE\r\n[Header]\r\nNumberStartingPoints=2\r\n"
            b"Waypoint1=13,18\r\nWaypoint2=22,20\r\n[Waypoints]\r\n0=18013\r\n1=20022\r\n")
    record = pack("<HHIBBB", 13, 18, 1, 0, 5, 0)
    grid = b"[IsoMapPack5]\r\n1=" + b64encode(block(record + bytes(4))) + b"\r\n"
    objects = b"[OverlayPack]\r\n1=" + overlay(255, 3) + b"\r\n"
    details = b"[OverlayDataPack]\r\n1=" + overlay(0, 7) + b"\r\n"
    return meta, record, grid, objects, details


def check(program, root):
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_VIDEO_DRIVER="dummy",
               SDL_RENDER_DRIVER="software", RA2_CONFIG_READONLY="1")

    def run(name, text, status=0, args=("--check-map",)):
        p = subprocess.run([program, "--game-dir", root, *args, name],
                           capture_output=True, text=True, timeout=8, env=env)
        if p.returncode != status or text not in p.stdout + p.stderr or "Sanitizer" in p.stderr:
            raise AssertionError(f"{name} returned {p.returncode}, expected {status}, {text}\n"
                                 f"{p.stdout}{p.stderr}")
        return p.stdout

    meta, record, grid, objects, details = terrain()
    data = meta + grid + objects + details
    file = root / "sample file.yrm"
    file.write_bytes(data)
    report = run(file.name, "MapClass 24x20 TEMPERATE, 940 cells, 1 stored tiles, height 0..5, 1 overlays")
    assert "ScenarioClass 2 starting points (13,18) (22,20)" in report
    battle = ("--self-test", "--encounter")
    run(file.name, "940 cells, vehicle (13,18) vs infantry (22,20)", args=battle)
    file.write_bytes(meta + b"49=-905\n62=104997\n" + grid + objects + details)
    run(file.name, "skipped 2 off-grid non-player waypoints")
    file.write_bytes(data)
    run(file.name, "Usage", 64, ("--self-test", "--check-map"))
    packet = b"[MultiMaps]\r\n1=Grid\r\n"
    local = root / "Local.YRO"
    local.write_bytes(archive({"Local.pkt": packet, "Grid.map": data}))
    (root / "Grid.map").write_bytes(b"must not shadow packaged entry")
    for name in (local.name, f"{local.name}:GRID.MAP"):
        assert run(name, "1 overlays") == report
        run(name, "MapPreviewClass 21x17", args=("--self-test", "--map"))
    run(local.name, "height map 24x20, 940 cells, 1 overlays, 2 starts", args=("--self-test", "--terrain"))
    (root / "MAPSMD03.MIX").write_bytes(archive({"ARCHIVED.MAP": data}))
    assert run("archived.map", "1 overlays") == report
    # Nest the theater and palette in real MIX directories. T switches to
    # original-size tile drawing in the same viewer as the height map.
    with TemporaryDirectory() as tiles:
        folder = Path(tiles)
        make_data(folder)
        sources = {p.name: p.read_bytes() for p in folder.iterdir() if p.suffix.lower() in (".tem", ".ini", ".pal")}
        (root / "RA2.MIX").write_bytes(archive({"ISOGEN.MIX": archive(sources)}))
    output = run("archived.map", "tiles rendered by Draw_Tile", args=("--self-test", "--terrain"))
    assert "ra2: 0 tiles rendered" not in output
    output = run("archived.map", "MapClass battle 940 cells", args=battle)
    assert "940 of 940 cells with TMP" in output, output
    # A map directory is an independent tile numbering scheme. Only the
    # second tile matches at first. The installation must not fill its gaps
    # (including a missing local palette) or hide the local tile.
    with TemporaryDirectory(prefix="ra2 地图 ") as path:
        external = Path(path) / "Река Été 河谷"
        external.mkdir()
        typed = Path(path) / "река éTÉ 河谷"
        level = external / "水边.yrm"
        level.write_bytes(data)
        view = ("--self-test", "--terrain")
        marker = "using terrain from map directory"
        assert marker not in run(level, "940 of 940 cells with TMP", args=battle)
        (external / "TemperatMD.ini").write_bytes(sources["TemperatMD.ini"])
        (external / "lake01.tem").write_bytes(sources["lake01.tem"])
        assert marker not in run(level, "940 of 940 cells with TMP", args=battle)
        (external / "ground02.tem").write_bytes(sources["ground02.tem"])
        assert marker in run(level, " 1 of 940 cells with TMP", args=battle)
        assert marker in run(level, "no theater tile art", args=view)
        # A case-insensitive map lookup must also select the local TMPs.
        # Falling back to RA2.MIX here would silently supply all 940 cells.
        assert marker in run(typed / "水边.YRM", " 1 of 940 cells with TMP", args=battle)
        (external / "ground01.tem").write_bytes(sources["ground01.tem"])
        (external / "Isotem.pal").write_bytes(sources["Isotem.pal"])
        package = external / "地图 包.zip"
        with ZipFile(package, "x") as bundle:
            bundle.write(local, "目录/Local.YRO")
        for field in (level, f"{package}:Local.YRO:Grid.map"):
            text = run(field, "tiles rendered by Draw_Tile", args=view)
            assert marker in text and "ra2: 0 tiles rendered" not in text
            assert marker in run(field, "940 of 940 cells with TMP", args=battle)
        mode = external.stat().st_mode
        try:
            external.chmod(mode & ~0o222)
            field = f"{typed / '地图 包.ZIP'}:Local.YRO:Grid.map"
            text = run(field, "tiles rendered by Draw_Tile", args=view)
            assert marker in text and "ra2: 0 tiles rendered" not in text
        finally:
            external.chmod(mode)
    run("Local.YRO:other.map", "MIX entry not found", 1)
    run("Local.YRO:../grid.map", "invalid map name", 1)
    local.write_bytes(archive({"Grid.map": data}))
    run(local.name, "MIX entry not found", 1)
    local.write_bytes(archive({"Local.pkt": b"[Other]\nA=B\n"}))
    run(local.name, "no MultiMaps entries", 1)
    local.write_bytes(archive({"Local.pkt": packet, "Grid.map": data})[:-10])
    run(local.name, "Truncated MIX", 1)
    file.write_bytes(meta.split(b"[Waypoints]")[0] + grid)
    run(file.name, "2 starting points (13,18) (22,20)")
    file.write_bytes(meta.split(b"[Header]")[0] + grid)
    run(file.name, "0 starting points")
    run(file.name, "at least two player start points", 1, battle)
    for bad, error in [
        (data.replace(b"24,20", b"330,190"), "Map Size"),
        (data.replace(b"20,12", b"23,12"), "LocalSize"),
        (data.replace(b"18013", b"518013"), "waypoint outside"),
        (data.replace(b"18013", b"1001"), "starting point outside"),
        (data.replace(b"Points=2", b"Points=9"), "number of player starts"),
        (meta + grid[:-4], "IsoMapPack5"),
        (meta + grid.replace(b"1=", b"2="), "unordered"),
        (meta + b"[IsoMapPack5]\n1=" + b64encode(block(record)), "incomplete"),
        (meta + b"[IsoMapPack5]\n1=" + b64encode(block(2 * record + bytes(4))), "duplicate"),
        (meta + grid + details, "without OverlayPack"),
        (meta + grid + objects[:-6], "OverlayPack"),
        (meta + grid + objects + details.replace(b"1=", b"1=#"), "OverlayDataPack"),
    ]:
        file.write_bytes(bad)
        run(file.name, error, 1)


if __name__ == "__main__":
    with TemporaryDirectory() as directory:
        check(Path(sys.argv[1]).resolve(), Path(directory))
