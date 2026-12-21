#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Draw two original walking machines and a twin-boom aircraft for Linux trials."""
from math import isqrt
from pathlib import Path
from struct import pack
import sys

sys.dont_write_bytecode = True
from outpost_art import palette, shp  # noqa: E402
from rover_model import voxel_part  # noqa: E402

SIZE = 64
# Screen directions in InfantryClass::HumanShape order. Map north (-Y)
# projects to screen NE (7); a north-west step projects straight up (0).
HEADINGS = ((0, -4), (-3, -3), (-4, 0), (-3, 3), (0, 4), (3, 3), (4, 0), (3, -3))
# Fore/aft distance and lift of one foot. The other foot is half a cycle ahead.
STRIDE = ((3, 0), (1, 0), (-1, 0), (-3, 0), (-1, 2), (2, 2))
SEQUENCES = (("Ready", 2), ("Walk", 6), ("FireUp", 3))

CONFIG = b"[InfantryImages]\r\nWalker=BEACON\r\nFixer=MENDER\r\n[AircraftModels]\r\nKite=TWIN\r\n"


class Frame:
    def __init__(self, heading):
        self.dx, self.dy = HEADINGS[heading]
        self.body = bytearray(SIZE * SIZE)
        self.shadow = bytearray(SIZE * SIZE)

    def point(self, side, forward, height):
        # SHAPE_CENTER places the ground point at the middle of the canvas.
        return (SIZE // 2 + round((forward*self.dx - side*self.dy) / 4),
                SIZE // 2 + round((forward*self.dy + side*self.dx) / 8) - height)

    def box(self, x, y, w, h, ink):
        assert 0 <= x < x+w <= SIZE and 0 <= y < y+h <= SIZE
        pixels = self.shadow if ink == 1 else self.body
        for row in range(y, y+h):
            i = row * SIZE + x
            pixels[i:i+w] = bytes([ink])*w

    def oval(self, x, y, rx, ry, ink):
        for v in range(-ry, ry+1):
            u = isqrt((ry*ry-v*v)*rx*rx) // ry
            self.box(x-u, y+v, 2*u+1, 1, ink)

    def rod(self, start, end, ink, radius=0):
        x, y = start
        dx, dy = end[0]-x, end[1]-y
        length = max(1, abs(dx), abs(dy))
        for i in range(length+1):
            self.box(x + round(i*dx/length) - radius, y + round(i*dy/length) - radius,
                     2*radius+1, 2*radius+1, ink)


def draw(heading, action, step, repair):
    f = Frame(heading)
    p = f.point
    walking, firing = action == "Walk", action == "FireUp"
    recoil = (0, 2, 1)[step] if firing else 0
    bob = int(walking and step % 3 != 0) - int(recoil == 2 or (action == "Ready" and step == 1))
    lamp = 11 if repair else 15
    f.oval(35, 33, 7, 2, 1)
    f.oval(39, 35, 5, 2, 1)

    # Draw the far leg first. Knee pistons move as the foot lifts.
    for side in sorted((-1, 1), key=lambda sign: sign*f.dx):
        reach, lift = STRIDE[(step + (3 if side < 0 else 0)) % 6] if walking else (0, 0)
        hip = p(side*2, 0, 8+bob)
        knee = p(side*3, 1 + reach//2, 5+lift)
        foot = p(side*3, reach, lift)
        toe = p(side*3, reach+2, lift)
        f.oval(*p(side*3, reach, 0), 2, 1, 1)
        f.rod(hip, knee, 2, 1)
        f.rod(knee, foot, 2, 1)
        f.rod(knee, foot, 5)
        f.box(knee[0]-1, knee[1]-1, 3, 2, 14 if repair else 24)
        f.rod(foot, toe, 2, 1)
        f.rod(foot, toe, 4)
        f.box(*toe, 1, 1, 6)

    # The team colour occupies palette indices 16..31. Use it on the
    # shoulders and belt so both the rear and front views show the owner.
    x, y = p(0, 0, 14+bob)
    f.box(x-5, y, 11, 8, 2)
    f.box(x-4, y+1, 9, 5, 5 if repair else 8)
    f.box(x-4, y+5, 9, 2, 21)
    f.box(x-3, y+5, 6, 1, 28)
    for side in (-1, 1):
        sx, sy = p(5*side, 0, 12+bob)
        f.oval(sx, sy, 2, 2, 2)
        f.box(sx-1, sy-1, 3, 3, 22)
        f.box(sx-1, sy-1, 3, 1, 30)
    # A brass toolbox or a slender charge pack on the left arm.
    swing = STRIDE[step][0]//2 if walking else 0
    cx, cy = p(-6, swing, 8+bob)
    f.rod(p(-5, 0, 11+bob), (cx, cy), 3, 1)
    if repair:
        f.box(cx-2, cy-2, 5, 6, 2)
        f.box(cx-1, cy-1, 3, 4, 14)
        f.box(cx-1, cy, 3, 1, 12)
        f.box(cx, cy, 1, 1, 7)
    else:
        f.box(cx-1, cy-2, 3, 6, 2)
        f.box(cx, cy-1, 1, 3, 10)

    # A square service hood and a round signal dome with a blinking mast.
    hx, hy = p(0, 0, 17+bob)
    if repair:
        f.box(hx-5, hy-3, 11, 7, 2)
        f.box(hx-4, hy-4, 9, 5, 13)
        f.box(hx-3, hy-5, 7, 4, 14)
        f.box(hx-5, hy-1, 11, 1, 15)
    else:
        f.oval(hx, hy, 5, 4, 2)
        f.oval(hx, hy-1, 4, 3, 4)
        f.oval(hx-1, hy-2, 3, 1, 36)
        tx, ty = p(-3, -2, 23+bob)
        f.rod((hx, hy-2), (tx, ty), 2)
        f.oval(tx, ty, 1, 1, 13 if action == "Ready" and step else lamp)
    # The roof chevron points the same way as the tool. The rear has
    # cooling slots instead of the bright front lens.
    for side in (-2, 2):
        f.rod(p(side, -2, 20+bob), p(0, 3, 20+bob), 7)
    if f.dy >= 0:
        vx, vy = p(0, 4, 17+bob)
        f.oval(vx, vy, 2, 2, 2)
        f.box(vx-1, vy-1, 3, 2, 10)
        f.box(vx, vy-1, 1, 1, 7 if action != "Ready" or not step else 11)
    else:
        vx, vy = p(0, -3, 17+bob)
        for shift in (-1, 1):
            f.box(vx+shift, vy-1, 1, 3, 3)

    # Right-hand emitter or forked repair tool. Flash on the first frame
    # so the action is visible even if the trial fires for just one tick.
    length = 9 - recoil if firing else 6 - swing
    z = (12 if firing else 10) + bob
    start, tip = p(5, 0, 12+bob), p(5, length, z)
    f.rod(p(5, 0, 0), p(5, length, 0), 1, 1)
    f.rod(start, tip, 2, 1)
    f.rod(start, tip, 5)
    if repair:
        f.rod(p(3, length, z), p(7, length, z), 6)
        for side in (3, 7):
            f.rod(p(side, length, z), p(side, length+2, z), 7)
    else:
        f.oval(*tip, 1, 1, 13)
        f.box(*tip, 1, 1, 15)
    if firing and step < 2:
        spark = p(5, length+3, z)
        f.oval(*spark, 3-step, 2-step, 10 if repair else 14)
        f.rod(spark, p(5, length+6-step, z), lamp)
        f.rod(p(5, length+3, z-2), p(5, length+3, z+2), 7)
    return f


def _wing(x, y):
    # The cockpit faces +X. Two outboard engines and vertical fins meet a
    # narrow stabilizer behind the center pod. 16..31 use the owner's colors.
    side = abs(y)
    if side <= 3 and -11 <= x <= 18 - 2*side:
        length = 4 if x < -8 or x > 12 else 7
        body = (2, 3, 21, 24, 28, 5, 6)[:length]
        if 0 <= x <= 10 and side <= 2:
            body += (8, 9, 11) if x < 8 else (9, 10)
        elif x <= -4:
            body += (2,) if x % 2 else (5,)
        return 1, body
    if 9 <= side <= 12 and -17 <= x <= 10:
        if x < -11:
            return 3, (3, 4, 20, 24, 29, 7) if side == 10 else (4, 5)
        if -9 <= x <= 5:
            if x == -9:
                return 1, (2, 12, 14, 15, 14, 12, 2)
            return 1, (2, 3, 4, 4, 5, 6, 4) if x < 2 else (2, 3, 23, 25, 29, 6)
        return 2, (3, 4, 5, 7)
    if -17 <= x <= -15 and side < 9:
        return 3, (21, 27, 30)
    if -8 <= x <= 9 - side//2:
        if side >= 18:
            return 3, (21, 26, 29)
        return 3, (3, 4, 7 if x == 8 - side//2 else 5)
    return 0, ()


def twin():
    return "TWIN", 37, 41, 0, 11, _wing


def aircraft():
    model, motion = voxel_part(*twin(), palette())
    # A small two-frame movement, so tests can also use a different frame
    # count from the generated aircraft in the trial.
    animated = motion[:16] + pack("<i", 2) + motion[20:] + pack("<12f", 1,0,0,0, 0,1,0,0, 0,0,1,1)
    return {"TWIN.VXL": model, "TWIN.HVA": animated}


def unit_files():
    files = {"TRIALART.INI": CONFIG, "UNITTEM.PAL": palette()}
    files.update(aircraft())
    names = ("BEACON", "MENDER")
    art = [f"[{name}]\nSequence=BotSteps\nRemapable=yes" for name in names]
    art.extend(("[TWIN]", "Voxel=yes", "[BotSteps]"))
    first = 0
    for action, count in SEQUENCES:
        art.append(f"{action}={first},{count},{count}")
        first += 8*count
    art += ["Guard=0,2,2", "Idle1=0,2,2", "Idle2=0,2,2", "Crawl=16,6,6", "FireProne=64,3,3"]
    files["ART.INI"] = ("\n".join(art) + "\n").replace("\n", "\r\n").encode("ascii")
    for name in names:
        frames = [draw(direction, action, step, name == "MENDER")
                  for action, count in SEQUENCES for direction in range(8) for step in range(count)]
        files[name + ".SHP"] = shp([f.body for f in frames] + [f.shadow for f in frames], SIZE, SIZE)
    return files


def write(folder):
    folder = Path(folder)
    if any(folder.iterdir()):
        raise FileExistsError(f"Expected an empty directory: {folder}")
    for name, data in unit_files().items():
        with (folder / name).open("xb") as out:
            out.write(data)


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description="Draw two eight-direction trial robots and a twin-boom aircraft in a new directory.")
    parser.add_argument("folder", type=Path)
    args = parser.parse_args()
    try:
        args.folder.mkdir(parents=True, exist_ok=False)
        write(args.folder)
    except OSError as error:
        parser.error(str(error))
