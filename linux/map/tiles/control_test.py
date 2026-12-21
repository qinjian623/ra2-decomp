#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the original theater loader, terrain stream and tactical viewport in one process."""
import subprocess
import sys
from pathlib import Path
from struct import pack
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[2]/"native"))
from map_view_test import block  # noqa: E402
from tiles_test import record, tmp  # noqa: E402


def fixtures(root):
    rules = (b"[Clear]\nFoot=100%\nTrack=100%\nWheel=100%\nBuildable=yes\n"
             b"[Road]\nFoot=100%\nTrack=100%\nWheel=100%\n"
             b"[Water]\nFoot=0\nTrack=0\nWheel=0\nFloat=1\n"
             b"[Rough]\nFoot=100%\nTrack=70%\nWheel=40%\n")
    (root/"RULESMD.INI").write_bytes(rules)
    cells = (pack("<HHIBBB",20,20,2,0,0,1) + pack("<HHIBBB",21,20,1,1,0,0) +
             pack("<HHIBBB",18,20,0,0,1,0) + bytes(4))
    (root/"TEST.BIN").write_bytes(block(cells))
    shape = pack("<4H4HB11xIB",0,1,1,1,0,0,1,1,1,32,1)
    (root/"C_SHADOW.SHP").write_bytes(shape)
    # Missing optional shadow sheets should leave null pointers.
    for snow, theater, ext in ((False,"TEMPERAT","TEM"),(True,"SNOW","SNO")):
        for n in range(1,5):
            if not snow: (root/f"SLOP0{n}Z.{ext}").write_bytes(shape)
        colors = (b"\x00\x00?\x3f\x00\x00\x00?\x00" if snow else b"?\x00\x00\x00?\x00\x00\x00?")
        (root/f"ISO{ext}.PAL").write_bytes(bytes(3)+colors+bytes(756))
        control = (b"[General]\nClearTile=0\n" + (b"RoughTile=1\n" if snow else b"WaterSet=1\n") +
                   b"[TileSet0000]\nFileName=Base\nSetName=Level\nTilesInSet=" +
                   (b"2\n" if snow else b"3\nLastTilesInSet=2\n") +
                   b"[TileSet0001]\nFileName=Field\nTilesInSet=1\n")
        (root/f"{theater}MD.INI").write_bytes(control)
        (root/f"BASE01.{ext}").write_bytes(tmp(record(1)))
        (root/f"BASE02.{ext}").write_bytes(tmp(record(1),record(2,kind=11,ramp=3)))
        (root/f"FIELD01.{ext}").write_bytes(tmp(record(3,kind=14 if snow else 9)))
        if not snow:
            (root/f"BASE03.{ext}").write_bytes(tmp(record(3)))


if __name__ == "__main__":
    with TemporaryDirectory() as folder:
        fixtures(Path(folder))
        subprocess.run([Path(sys.argv[1]).resolve()], cwd=folder, check=True, timeout=25)
