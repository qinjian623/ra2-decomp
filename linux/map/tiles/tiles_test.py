#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Original Windows TMP layout. Independent of the C++ record definition."""
import subprocess
import sys
from pathlib import Path
from struct import pack
from tempfile import TemporaryDirectory


def record(color, *, depth=None, extra=b"", extra_width=8, kind=0, ramp=0):
    # The base diamond has 29 rows with 4,8,...,60,...,8,4 bytes.
    base = bytes([color])*900
    z = b"" if depth is None else bytes([depth])*900
    extra_z = bytes([depth])*len(extra) if z else b""
    flags = (1 if extra else 0) | (2 if z else 0)
    offset = 52 + 900 + len(z)
    head = pack("<9iIBbb6B3x", 0, 0, offset if extra else 0, 952 if z else 0,
                offset + len(extra) if extra_z else 0, 26, -2, extra_width, len(extra)//extra_width,
                flags, 5, kind, ramp, 64, 0, 0, 0, 64, 0)
    return head + base + z + extra + extra_z


def tmp(*cells):
    offset = 16 + 4*len(cells)
    header = pack("<4I", len(cells), 1, 60, 30)
    for cell in cells:
        header += pack("<I", offset if cell else 0)
        offset += len(cell)
    return header + b"".join(cells)


def make_data(root):
    palette = bytearray(768)
    palette[3:12] = bytes([63, 0, 0, 0, 63, 0, 0, 0, 63])
    (root / "Isotem.pal").write_bytes(palette)
    (root / "TemperatMD.ini").write_bytes(
        b"[TileSet0000]\r\nFileName=Ground\r\nTilesInSet=3\r\nLastTilesInSet=2\r\n"
        b"[TileSet0001]\r\nFileName=Lake\r\nTilesInSet=1\r\n")
    red, green, blue = record(1), record(2), record(3, kind=9)
    (root / "ground01.tem").write_bytes(tmp(red, b"", green))
    (root / "ground02.tem").write_bytes(tmp(record(1, depth=4)))
    (root / "lake01.tem").write_bytes(tmp(blue))
    extra = bytes([3, 0, 2, 1]*4)
    # A 3x1 extension and its depth mask can put the next tile at offset 2 mod 4.
    odd = record(2, depth=3, extra=extra[:3], extra_width=3)
    (root / "wide.tmp").write_bytes(tmp(odd, blue))
    (root / "raised.tmp").write_bytes(tmp(record(2, depth=12, extra=extra)))
    (root / "flat.tmp").write_bytes(tmp(record(1, extra=extra)))
    (root / "short.tmp").write_bytes(tmp(red)[:-1])
    (root / "shortz.tmp").write_bytes(tmp(record(2, depth=2))[:-1])
    (root / "shortx.tmp").write_bytes(tmp(record(2, extra=extra))[:-1])
    (root / "offset.tmp").write_bytes(pack("<5I", 1, 1, 60, 30, 0) + red)
    (root / "badsize.tmp").write_bytes(pack("<5I", 1, 1, 50, 30, 20) + red)
    # Headless simulation can use the TMP records without a palette.
    (root / "SnowMD.ini").write_bytes(b"[TileSet0000]\r\nFileName=Test\r\nTilesInSet=2\r\n")
    (root / "test01.sno").write_bytes(tmp(record(1, kind=11, ramp=3),
                                         record(1, kind=7), record(1, kind=14)))
    (root / "test02.sno").write_bytes(tmp(record(1, kind=-1), record(1, ramp=58)))


if __name__ == "__main__":
    with TemporaryDirectory() as folder:
        root = Path(folder)
        make_data(root)
        # The C++ catalog test checks Snow's road and ramp without a palette.
        # Only the classic control file is present for this theater.
        (root / "SnowMD.ini").rename(root / "Snow.ini")
        # Temperate must keep MD's tile numbering, including the inserted
        # ground tile before the lake. Urban must reject the bad MD catalog
        # even though its classic counterpart would be valid.
        classic = b"[TileSet0000]\r\nFileName=Lake\r\nTilesInSet=1\r\n"
        (root / "Temperat.ini").write_bytes(classic)
        (root / "Urban.ini").write_bytes(classic)
        (root / "UrbanMD.ini").write_bytes(b"[TileSet0000]\r\nTilesInSet=-2\r\n")
        subprocess.run([Path(sys.argv[1]).resolve()], cwd=folder, check=True, timeout=25)
