# SPDX-License-Identifier: GPL-3.0-or-later
"""Small original terrain and eight-direction scout sprites for the engine tests."""
from base64 import b64encode
from math import cos, sin, pi
from struct import pack

from map_view_test import block
from tiles_test import record, tmp


def palette():
    colors = [
        0x000000, 0x445F55, 0x4A675B, 0x506E61, 0x577565, 0x628169, 0x76916F, 0x39554E,
        0x736E5E, 0x817D68, 0x8E8A74, 0x9B997C, 0xA39D82, 0xACAA91, 0xC6BD9D, 0x686958,
        # The engine remaps indices 16-31 to house colours.
        *[i * 0x0E0000 for i in range(1, 17)],
        0x0A1924, 0x192932, 0x2B414C, 0x46565B, 0xA0B5AF, 0xD5E4C8, 0xFFF4D2, 0xFFFFFE,
        0x023A49, 0x169899, 0x46E9CC, 0xF5CC68, 0xF78549, 0xCAC4AE, 0xCDD9E2, 0x628296,
    ]
    return bytes(((color >> shift) & 255) >> 2 for color in colors for shift in (16, 8, 0)).ljust(768, b"\0")


def tile(seed, sand=False):
    pixels = bytearray()
    for y in range(29):
        width = 60 - 4 * abs(14 - y)
        for x in range(width):
            seed = (1103515245 * seed + 12345) & 0x7FFFFFFF
            fleck = seed >> 24
            light = 6 if fleck < 3 else 5 if fleck < 9 else 3 if fleck < 96 else 4
            if x < 2 or x >= width - 2:
                light = 2 if y > 14 else 4
            if 4 < x < width - 4 and 4 < y < 23 and fleck > 124:
                light = 1
            pixels.append((8 if sand else 0) + light)
    return record(1)[:52] + pixels


def scout(direction, shadow):
    image = bytearray()
    angle = direction * pi / 4
    for row in range(36):
        for col in range(48):
            x, y = col - 23.5, row - 17.5
            color = 0
            if shadow:
                image.append(int(((x - 3) / 19)**2 + ((y - 3) / 10)**2 < 1))
                continue
            for h in range(7):
                f = x * sin(angle) - (y + h) * 2 * cos(angle)
                side = abs(x * cos(angle) + (y + h) * 2 * sin(angle))
                if -14 < f < 14 and 8 < side < 13:
                    color = 32 if h < 3 else 34 if int(f) % 4 else 33
                if -14 < f < 15 and side < 10 - max(0, f - 8) / 2:
                    color = 32 if h < 2 else 22 if h < 6 else 27
                    if h == 6:
                        if side > 8 or f < -12:
                            color = 35
                        elif f < -8:
                            color = 33
                        elif f > 9:
                            color = 37 if side > 4 else 30
            if (x / 8)**2 + ((y + 8) / 5)**2 < 1:
                color = 33 if y > -6 else 35
            if (x / 6)**2 + ((y + 10) / 3.4)**2 < 1:
                color = 42 if y < -11 else 41 if y < -9 else 40
            f = x * sin(angle) - (y + 10) * 2 * cos(angle)
            side = abs(x * cos(angle) + (y + 10) * 2 * sin(angle))
            if 3 < f < 21 and side < 2:
                color = 43 if f > 17 else 36 if side < 1 else 33
            image.append(color)
    return image


def shapes(width, height, images):
    header = pack("<4H", 0, width, height, len(images))
    frames = b"".join(pack("<4HB11xI", 0, 0, width, height, 0, 8 + len(images) * 24 + i * width * height)
                       for i in range(len(images)))
    return header + frames + b"".join(images)


def beacons(root):
    # The engine remaps the pin to the issuing player's colour. The second
    # half of the sheet highlights the selected marker.
    frames = []
    for selected in (False, True):
        for tick in range(12):
            data = bytearray()
            for y in range(-24, 24):
                for x in range(-24, 24):
                    ink = 0
                    r = abs(x) + 2 * abs(y)
                    if abs(r - (8 + tick)) < 2:
                        ink = 43 if selected else 37 if tick < 3 else 22 + (11 - tick) // 2
                    if -19 <= y <= -2 and abs(x) <= 1:
                        ink = 39 if not x else 32
                    diamond = abs(x) + abs(y + 16)
                    if diamond <= 7:
                        ink = 32 if diamond == 7 else 43 if selected else 29
                    if diamond <= 2:
                        ink = 39
                    data.append(ink)
            frames.append(data)
    (root / "PBEACON.SHP").write_bytes(shapes(48, 48, frames))
    rings = [bytes(43 if abs(x) + abs(y) == radius else 0
                   for y in range(-5, 6) for x in range(-5, 6)) for radius in range(1, 6)]
    (root / "RDRBEACN.SHP").write_bytes(shapes(11, 11, rings))


def cursor():
    arrow = bytearray(16 * 16)
    cross = bytearray(16 * 16)
    for y in range(16):
        for x in range(16):
            if y < 14 and x <= y * 2 / 3 and x + y < 17:
                arrow[y * 16 + x] = 37 if x and x < y * 2 / 3 - 1 and x + y < 15 else 32
            r = (x - 8)**2 + (y - 8)**2
            if 25 <= r <= 42 or (x == 8 or y == 8) and r >= 9:
                cross[y * 16 + x] = 36 if r <= 30 else 43
    return shapes(16, 16, [arrow] * 18 + [cross] * 502)


def field(root):
    colors = palette()
    (root / "Isotem.pal").write_bytes(colors)
    (root / "unittem.pal").write_bytes(colors)
    (root / "MOUSE.SHA").write_bytes(cursor())
    (root / "MOUSEPAL.PAL").write_bytes(colors)
    (root / "ground01.tem").write_bytes(tmp(tile(3)))
    (root / "ground02.tem").write_bytes(tmp(tile(91, True)))
    (root / "PROBE.SHP").write_bytes(shapes(48, 36, [scout(d, shadow) for shadow in (False, True) for d in range(8)]))
    # A winding dirt road. Both tiles are passable, level ground.
    cells = b"".join(pack("<HHIBBB", x, y, 1, 0, 0, 0)
                     for x in range(8, 32) for y in range(8, 32)
                     if 26 <= x+y <= 60 and abs(x - y - round(2 * sin((x+y) * .26))) <= 1)
    # Exercise lines longer than the old 128-byte UU decoder buffer.
    encoded = b64encode(block(cells + bytes(4)))
    return b"[IsoMapPack5]\r\n" + b"".join(
        b"%d=%s\r\n" % (i // 288 + 1, encoded[i:i + 288]) for i in range(0, len(encoded), 288))
