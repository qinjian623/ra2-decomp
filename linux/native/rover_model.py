# SPDX-License-Identifier: GPL-3.0-or-later
"""Original four-wheel scout with a separately aimed turret and barrel."""
from math import isqrt
from struct import pack

from pathlib import Path
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "map" / "tiles"))
from mission_art import palette  # noqa: E402


# A column is (bottom Z, palette indices from bottom to top). The origin
# lies below the turret ring. Positive X points towards the headlights.
def _hull(x, y):
    side = abs(y)
    if side >= 9:
        # Four round tyres, with a bright hub and a recessed rim on each
        # outer face. Leave the ground between the axles clear.
        dx = abs(x) - 9
        if abs(dx) > 4:
            return 0, ()
        radius = isqrt(19 - dx * dx)
        wheel = []
        for dz in range(-radius, radius + 1):
            r2 = dx * dx + dz * dz
            if side == 12 and r2 <= 6:
                wheel.append(37 if r2 <= 1 else 47)
            elif dz >= 2 and dx % 2:
                wheel.append(34)
            else:
                wheel.append(33 if dz > 0 else 32)
        return 4 - radius, wheel

    if abs(x) == 15:
        return (3, (32, 35)) if side <= 5 else (0, ())
    if side > 8 - max(0, x - 8, -x - 10) // 2:
        return 0, ()
    if x == 14:
        return 3, (32, 34, 38, 39) if side >= 4 else (32, 33, 33, 35)
    if x == -14:
        return 3, (32, 34, 44 if side >= 4 else 33, 35)

    deck = (32, 34, 21, 24, 27)
    if side >= 7:
        return 2, deck + (35,)
    if x <= -8:
        # Slotted engine cover behind the turret.
        return 2, deck + (33 if x % 2 and side < 5 else 36,)
    if 6 <= x <= 12:
        if side == 6 or x == 6:
            return 2, deck + (35, 34, 35)
        # Sloped, split windscreen with a turquoise reflection.
        glass = (40, 41, 42 if y < 0 else 41) if y else (34, 35, 36)
        return 2, deck + (35,) + glass[:min(3, 13 - x)]
    return 2, deck + (29 if side <= 2 else 36,)


def _turret(x, y):
    side = abs(y)
    if abs(x) + side > 8 or x == 6:
        return 0, ()
    wall = (33, 20, 23, 26, 29)
    if (x + 2) ** 2 + y * y <= 6:
        return 8, wall + (35, 36)
    if 1 <= x <= 4 and -4 <= y <= -3:
        return 8, wall + (40, 42)
    if x == -6 or side == 5:
        return 8, wall
    return 8, wall + (30,)


def _barrel(x, y):
    side = abs(y)
    if x < 6:
        return 0, ()
    if x <= 8:
        return 11, (33, 34, 35, 36)
    if x >= 18:
        return 11, (44, 32 if x == 20 and not y else 43, 43, 38)
    if side <= 1:
        return 11, (33, 35, 46 if not y else 36)
    return 0, ()


def voxel_part(name, width, length, base, height, column, colors_table=None):
    first, last, spans = [], [], bytearray()
    for row in range(length):
        for col in range(width):
            bottom, colors = column(col - width // 2, row - length // 2)
            if not colors:
                first.append(-1)
                last.append(-1)
                continue
            first.append(len(spans))
            spans.extend((bottom - base, len(colors)))
            for color in colors:
                spans.extend((color, 1))
            spans.append(len(colors))
            gap = base + height - bottom - len(colors)
            if gap:
                spans.extend((gap, 0, 0))
            last.append(len(spans) - 1)

    offset = 4 * width * length
    body = pack(f"<{len(first) * 2}i", *first, *last) + spans
    identity = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)
    label = name.encode("ascii")
    header = pack("<16s4i2B", b"Voxel Animation", 1, 1, 1, len(body), 16, 31)
    layer = pack("<16siiB3x", label, 0, 1, 2)
    bounds = (-width / 2, -length / 2, base, width / 2, length / 2, base + height)
    tail = pack("<3i19f4B", 0, offset, 2 * offset, 0.5, *identity, *bounds, width, length, height, 4)
    animation = pack("<16s2i16s12f", label, 1, 1, label, *identity)
    return header + (colors_table or palette()) + layer + body + tail, animation


def parts():
    return (("ROVER", 31, 25, 0, 11, _hull),
            ("ROVERTUR", 13, 11, 8, 7, _turret),
            ("ROVERBARL", 41, 5, 11, 4, _barrel))


def rover():
    """Return three single-layer VXL models and their one-frame HVAs."""
    files = {}
    for name, width, length, base, height, column in parts():
        files[name + ".VXL"], files[name + ".HVA"] = voxel_part(name, width, length, base, height, column)
    return files


def write_rover(folder):
    folder.mkdir(parents=True, exist_ok=False)
    for filename, data in rover().items():
        (folder / filename).write_bytes(data)
    (folder / "ART.INI").write_bytes(b"[ROVER]\r\nVoxel=yes\r\n")
    (folder / "TRIALART.INI").write_bytes(b"[VehicleModels]\r\nProbe=ROVER\r\n")


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description="Export the scout's sample VXL and HVA files to a new folder.")
    parser.add_argument("folder", type=Path)
    args = parser.parse_args()
    try:
        write_rover(args.folder)
    except OSError as error:
        parser.error(str(error))
