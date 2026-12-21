#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise original VXL, HVA and VPL readers with simple generated solids."""
from pathlib import Path
from struct import pack
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "native"))
from startup_test import archive  # noqa: E402

IDENTITY = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)
RGB = bytes([0, 0, 0, 63, 0, 0, 0, 63, 0, 0, 0, 63]) + bytes(252 * 3)


def vxl(*colors, normals=4, normal=255, sparse=False, width=5.0, height=4.0):
    # The 5 by 3 by 4 box has one vertical span in each column. The byte
    # size of the first layer deliberately leaves the next table unaligned.
    headers, body, tail = b"", b"", b""
    for index, color in enumerate(colors):
        headers += pack("<16siiB3x", b"box", index, 1, 2)
        start = len(body)
        first, last, data = [], [], b""
        for i in range(15):
            if sparse and i % 3 == 0:
                first.append(-1)
                last.append(-1)
                continue
            first.append(len(data))
            pixel = bytes([color, normal]) if normals else bytes([color])
            if sparse:
                data += bytes([0, 1]) + pixel + bytes([1, 1, 2]) + pixel * 2 + bytes([2])
            else:
                data += bytes([0, 4]) + pixel * 4 + bytes([4])
            last.append(len(data)-1)
        body += pack("<30i", *first, *last) + data
        tail += pack("<3i19f4B", start, start+60, start+120, 0.5, *IDENTITY,
                     -width/2, -1.5, -height/2, width/2, 1.5, height/2, 5, 3, 4, normals)
    return (pack("<16s4i2B", b"Voxel Animation", 1, len(colors), len(colors),
                 len(body), 16, 31) + RGB + headers + body + tail)


def hva(layers, flipped=False):
    data = pack("<16s2i", b"test", 2, layers) + pack("<16s", b"box") * layers
    for frame in range(2):
        for layer in range(layers):
            matrix = list(IDENTITY)
            matrix[3] = 16 * (layer + frame)
            if flipped:
                matrix[5] = matrix[10] = -1
            data += pack("<12f", *matrix)
    return data


def fixtures(root):
    model, motion = vxl(1), hva(1)
    # Non-neutral normals change red to blue at all light levels except 16.
    tables = bytearray()
    for level in range(32):
        table = bytearray(range(256))
        if level != 16:
            table[1] = 3
        tables.extend(table)
    light = pack("<4i", 16, 31, 32, 0) + RGB + tables
    package = archive({"BOX.VXL": model, "BOX.HVA": motion, "VOXELS.VPL": light,
                       "UNITTEM.PAL": RGB[:3] + bytes([0, 63, 0]) + RGB[6:]})
    (root / "Models.mix").write_bytes(package)
    (root / "double.vxl").write_bytes(vxl(1, 2))
    (root / "no_palette.vxl").write_bytes(model[:16] + bytes(4) + model[20:32] + model[32+770:])
    (root / "double.hva").write_bytes(hva(2))
    (root / "bare.vxl").write_bytes(vxl(1, normals=0))
    (root / "sparse.vxl").write_bytes(vxl(1, sparse=True))
    (root / "reverse.hva").write_bytes(hva(1, flipped=True))
    (root / "lit.vxl").write_bytes(vxl(1, normal=0))
    (root / "large.vxl").write_bytes(vxl(1, width=300))
    # The projected 247 by 247 box leaves one pixel after its safety margin.
    (root / "edge.vxl").write_bytes(vxl(1, width=247, height=300))
    # File sizes and fields are independent of the C++ layout.
    body = 32 + 770 + 28
    tail = len(model) - 92
    invalid = {
        "short.vxl": model[:-1],
        "cut.vxl": model[:20],
        "short.hva": motion[:-1],
        "cut.hva": motion[:6],
        "short.vpl": light[:-1],
        "layers.vxl": model[:20] + pack("<I", 0xffffffff) + model[24:],
        "frames.hva": motion[:16] + pack("<I", 0x7fffffff) + motion[20:],
        "zero.hva": motion[:16] + bytes(4) + motion[20:],
        "nan.hva": motion[:40] + pack("<f", float("nan")) + motion[44:],
        "info.vxl": model[:818] + pack("<i", -1) + model[822:],
        "offset.vxl": model[:tail] + pack("<i", -1) + model[tail+4:],
        "column.vxl": model[:body] + pack("<i", 9999) + model[body+4:],
        "back.vxl": model[:body+60] + pack("<i", 99) + model[body+64:],
        "skip.vxl": model[:body+120] + bytes([255]) + model[body+121:],
        "empty.vxl": model[:body+120] + bytes(2) + model[body+122:],
        "run.vxl": model[:body+121] + bytes([5]) + model[body+122:],
        "norm.vxl": model[:-1] + bytes([5]),
        "size.vxl": model[:-4] + bytes([0]) + model[-3:],
    }
    for name, data in invalid.items():
        (root / name).write_bytes(data)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        fixtures(Path(folder))
        subprocess.run([Path(sys.argv[1]).resolve()], cwd=folder, timeout=25, check=True)
