#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Two loopback processes with independent game directories and generated terrain."""
from base64 import b64encode
from pathlib import Path
from struct import pack
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "native"))
from lan_test import exchange  # noqa: E402
from landscape_test import block, make_data, terrain  # noqa: E402
from tiles_test import record, tmp  # noqa: E402


def install(root, host, mode):
    root.mkdir(exist_ok=True)
    make_data(root)
    meta = terrain()[0].replace(b"13,18", b"14,18").replace(b"18013", b"18014")
    meta = meta.replace(b"22,20", b"21,20").replace(b"20022", b"20021")
    if mode == "map-size":
        meta = meta.replace(b"Size=0,0,24,20", b"Size=0,0,25,21")
    if mode == "map-local":
        meta = meta.replace(b"LocalSize=2,2,20,12", b"LocalSize=2,2,19,12")
    if mode == "map-start":
        meta = meta.replace(b"21,20", b"22,20").replace(b"20021", b"20022")
    height = 4 if mode == "map-height" else 3
    tile = 0 if mode == "map-tile" else 1
    grid = pack("<HHIBBB", 16, 17, tile, 0, height, 0) + bytes(4)
    data = meta + b"[IsoMapPack5]\r\n1=" + b64encode(block(grid)) + b"\r\n"
    (root / ("host.map" if host else "guest.mpr")).write_bytes(data)
    if mode == "map-ground":
        (root / "ground02.tem").write_bytes(tmp(record(1, kind=9)))
    if mode == "map-ramp":
        (root / "ground02.tem").write_bytes(tmp(record(1, ramp=1)))
    speed = b"0.75" if mode == "map-rules" else b"1"
    (root / "RULESMD.INI").write_bytes(b"[Clear]\r\nFoot=1\r\nWheel=1\r\nTrack=" + speed + b"\r\n")


def check(exe, root):
    install(root / "host", True, "map")
    for mode in ("map", "map-size", "map-local", "map-start", "map-height", "map-tile",
                 "map-ground", "map-ramp", "map-rules", "map-default"):
        install(root / "guest", False, mode)
        exchange(exe, mode, root)
        host = (root / "host" / "host.trace").read_bytes()
        guest = (root / "guest" / "guest.trace" if mode != "map-default" else root / "guest.trace").read_bytes()
        if mode == "map":
            if not host or host != guest:
                raise AssertionError("LAN peers disagreed on the generated map")
            print(f"Original map loader, {len(host.splitlines())} matching duel frames")
        elif host or guest:
            raise AssertionError(f"{mode}: runs with incompatible game data entered play")


if __name__ == "__main__":
    program = Path(sys.argv[1]).resolve(strict=True)
    with TemporaryDirectory(prefix="ra2 duel map ") as directory:
        check(program, Path(directory))
    for argument in sys.argv[2:]:
        sample = Path(argument).resolve(strict=True)
        print(f"Checking player starts and initial LAN frames on {sample.name}", flush=True)
        exchange(program, "map-sample", sample.parent, sample.name)
