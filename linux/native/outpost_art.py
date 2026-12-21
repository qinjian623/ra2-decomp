#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Draw an original signal house and twin arched workshop for the Linux trials."""
from math import isqrt
from pathlib import Path
from struct import pack

W, H = 144, 176
CONFIG = b"""[BuildingImages]
Hub=OUTPOST
Post=BARRACK
[BuildingBuildups]
Hub=BUILDUP
Post=BUILDUP
[Cameos]
Hub=HUBICON
Post=POSTICON
""".replace(b"\n", b"\r\n")


def palette():
    # Transparent, shadow, steel, cream, glass, fire. The player owns 16..31.
    rgb = [0, 0x101619, 0x12232D, 0x243E4B, 0x496475, 0x92A6AB, 0xDEDBBD, 0xFFF6D2,
           0x103844, 0x176071, 0x30A8AF, 0xA6F3E7, 0x692E24, 0xC6502B, 0xFA962D, 0xFFE181,
           *[0x501609 + n * 0x0B0802 for n in range(16)],
           0x292629, 0x4C4643, 0x6F6A60, 0xA19A87, 0x508C97, 0x88B7AE, 0xF4CCA0, 0xFEAF6F]
    return bytes((c >> shift) & 63 for c in rgb for shift in (18, 10, 2)).ljust(768, b"\0")


def shp(frames, w=W, h=H):
    # Raw indexed SHP. Building shadows follow all the main frames.
    count = len(frames)
    header = pack("<4H", 0, w, h, count)
    rows = b"".join(pack("<4HB11xI", 0, 0, w, h, 0, 8 + 24 * count + n * w * h) for n in range(count))
    return header + rows + b"".join(frames)


class Drawing:
    def __init__(self):
        self.body, self.shadow = bytearray(W * H), bytearray(W * H)
        self.box(1, 1, 28, 28, 0, 4, 5, 3, 2)
        self.box(2, 2, 26, 26, 4, 1, 4, 6, 5)

    def rect(self, x, y, w, h, color, cast=False):
        pixels = self.shadow if cast else self.body
        assert 0 <= x <= x+w <= W and 0 <= y <= y+h <= H
        for row in range(y, y+h):
            left = row * W + x
            pixels[left:left+w] = bytes([color]) * w

    def oval(self, x, y, rx, ry, color, cast=False):
        for v in range(-ry, ry+1):
            u = isqrt((ry*ry - v*v) * rx*rx) // ry
            self.rect(x-u, y+v, 2*u+1, 1, color, cast)

    def box(self, x, y, width, depth, z, height, top, left=5, right=4):
        # The back corner of the 30 by 30 footprint stays at the sprite centre.
        for k in range(-depth, width):
            col = W//2 + 2*(x-y+k)
            back, front = abs(k), min(2*width-k, 2*depth+k)
            base = H//2 + x+y
            self.rect(col, base+front-z-height, 2, height, left if k < width-depth else right)
            self.rect(col, base+back-z-height, 2, front-back, top)
            self.rect(col+4+(z+height)//3, base+back+3, 2, front-back, 1, True)

    def scorch(self, x, y):
        for dx, dy, radius, color in ((0, 0, 12, 33), (-3, 1, 9, 32), (6, -2, 6, 2),
                                      (-3, 0, 5, 12), (-1, -2, 3, 13), (0, -1, 2, 15)):
            self.oval(x+dx, y+dy, radius, max(1, radius//2), color)
        for i in range(5):
            self.oval(x+2*i, y-6-6*i, 3+i, 3+i, 32+i%3)
            self.oval(x+2*i-2, y-7-6*i, 2+i//2, 2+i//2, 34+i//4)


def signal_house(damaged):
    s = Drawing()
    s.box(4, 4, 22, 22, 5, 17, 6)
    for i in (6, 10, 17, 21):
        s.box(i, 26, 3, 1, 11, 7, 6, 9, 3)
        s.box(26, i, 1, 3, 11, 7, 5, 3, 8)
    s.box(13, 26, 4, 1, 5, 12, 15, 2, 3)
    s.box(3, 3, 24, 24, 22, 4, 7, 26, 21)
    s.box(5, 5, 20, 20, 26, 1, 4)
    s.oval(94, 123, 20, 10, 1, True)
    # Round observation deck with alternating panes and two bright metal rims.
    y = 68 if not damaged else 76
    for step in range(91, y-1, -1):
        s.oval(72, step, 19, 9, 3 if step > 86 else 8)
    for dx in range(-18, 19, 6):
        drop = isqrt(19**2-dx**2)//2
        s.rect(70+dx, y+drop, 4, 11, 32 if damaged else (10 if dx < 0 else 9))
        if not damaged:
            s.rect(70+dx, y+drop, 1, 8, 11)
    for dy, color in ((3, 3), (1, 21), (0, 28), (-2, 7)):
        s.oval(72, y+dy, 22, 10, color)
    s.oval(72, y-3, 15, 7, 24)
    if damaged:
        s.scorch(76, y-3)
    else:
        s.rect(71, 24, 3, y-26, 2)
        s.rect(71, 24, 1, y-26, 6)
        for i in range(24):
            s.rect(74+i, 27+(i//5 % 3), 1, 11-max(0, i-16), 29 if i < 11 else 25)
        s.oval(72, 23, 2, 2, 15)
        s.rect(92, 122, 18, 2, 1, True)
        for i in range(14):
            s.rect(110+i, 122+i//6, 1, 4-i//5, 1, True)
    return s


def workshop(damaged):
    s = Drawing()
    s.box(4, 4, 21, 22, 5, 15, 3)
    for i in range(5, 24, 4):
        s.box(i, 26, 3, 1, 11, 6, 7, 10, 8)
        s.box(i, 26, 1, 1, 12, 4, 11, 11, 9)
    for y in (4, 15):
        for i in range(11):
            top = 20 + isqrt(144-4*(i-5)**2)
            if damaged and y == 4 and 1 < i < 8:
                top -= 6 + i % 3
            s.box(4, y+i, 21, 1, 20, top-20, 21+i, 19, 4)
            for x in (4, 11, 18, 24):
                s.box(x, y+i, 1, 1, top, 1, 7, 5, 4)
        s.box(25, y+2, 1, 7, 5, 13, 6, 3, 2)
        s.box(26, y+3, 1, 5, 5, 10, 4, 8, 12 if damaged else 14)
        for z in (11, 13, 15):
            s.box(26, y+3, 1, 5, z, 1, 5, 3, 4)
        s.box(25, y+1, 3, 9, 18, 2, 6, 26, 21)
    if damaged:
        s.scorch(90, 88)
    else:
        s.box(21, 6, 3, 3, 28, 19, 5, 4, 3)
        s.box(20, 5, 5, 5, 47, 2, 6, 14, 13)
        s.box(21, 6, 3, 3, 49, 0, 2)
    return s


def construction(step):
    s = Drawing()
    h = 4*step
    for i in (5, 14, 23):
        s.box(i, 4, 2, 21, 5, 2, 6)
    if step:
        for x in (5, 23):
            for y in (5, 23):
                s.box(x, y, 2, 2, 5, h, 7, 6, 3)
        if step >= 3:
            s.box(6, 6, 18, 18, 5, h-4, 4)
        for i in (5, 23):
            s.box(i, 5, 2, 20, 5+h, 2, 6, 26, 21)
            s.box(5, i, 20, 2, 5+h, 2, 7, 26, 21)
    return s


def icon(body):
    pixels = bytearray()
    for y in range(48):
        for x in range(60):
            sky = 36 + int(y >= 8) + int(y >= 15) + int(y >= 19)
            if (x-47)**2 + (y-12)**2 < 64:
                sky = 7
            ground = 3 if y > 24 + (x//4 % 4) else sky
            # The engine draws each button's caption over the last 12 rows.
            if y >= 36:
                pixels.append(3)
            else:
                pixels.append(body[(26+3*y)*W + 12+2*x] or ground)
    return shp([pixels], 60, 48)


def write(folder):
    folder = Path(folder)
    if any(folder.iterdir()):
        raise FileExistsError(f"Expected an empty directory: {folder}")
    colors = palette()
    art = (b"[OUTPOST]\r\nFoundation=2x2\r\nBuildup=BUILDUP\r\nCameo=HUBICON\r\n"
           b"[BARRACK]\r\nFoundation=2x2\r\nBuildup=BUILDUP\r\nCameo=POSTICON\r\n")
    files = {"TRIALART.INI": CONFIG, "ART.INI": art, "UNITTEM.PAL": colors, "CAMEO.PAL": colors}
    for name, draw in (("OUTPOST", signal_house), ("BARRACK", workshop), ("BUILDUP", construction)):
        stages = [draw(n) for n in range(6 if name == "BUILDUP" else 2)]
        files[name+".SHP"] = shp([s.body for s in stages] + [s.shadow for s in stages])
        if name != "BUILDUP":
            files["POSTICON.SHP" if name == "BARRACK" else "HUBICON.SHP"] = icon(stages[0].body)
    for name, data in files.items():
        with (folder / name).open("xb") as output:
            output.write(data)


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description="Draw sample trial buildings in a new directory.")
    parser.add_argument("folder", type=Path)
    args = parser.parse_args()
    try:
        args.folder.mkdir(parents=True, exist_ok=False)
        write(args.folder)
    except OSError as error:
        parser.error(str(error))
