# SPDX-License-Identifier: GPL-3.0-or-later
"""Original utility vehicles and watercraft for the Linux trials."""
from math import isqrt

from outpost_art import palette
from rover_model import voxel_part


# The bow or cab faces +X. Every column is a single solid span, bottom first.
# 2..7 steel, 8..11 glass, 12..15 amber, 16..31 house paint, 32..39 trim.
EMPTY = 0, ()


def _hauler(x, y):
    s = abs(y)
    if x >= 17:
        # A comb of short teeth under a striped intake lip.
        if s > 12 or (x == 21 and y % 3):
            return EMPTY
        return 0, (2, 5) if x == 21 else (2, 4, 12, 14 if (y+1) % 6 < 3 else 3)
    if s >= 11:
        # Three axles. Only the outer faces show the rims and brass hubs.
        dx = min(abs(x-centre) for centre in (-13, -4, 11))
        if dx > 4:
            return EMPTY
        r = isqrt(18-dx*dx)
        tyre = []
        for dz in range(-r, r+1):
            d = dx*dx + dz*dz
            if s == 14 and d <= 7:
                tyre.append(15 if d <= 1 else 34)
            else:
                tyre.append(33 if d > 9 and dx % 2 else 32)
        return 4-r, tyre
    if x < -18:
        return EMPTY
    deck = (2, 3, 21, 25, 28)
    if x <= 5:
        # High-sided ore hopper, with steel ribs, a bevel and loose aggregate.
        if s >= 9 or x <= -17 or x >= 4:
            rim = (3, 4, 5, 5, 6) if x % 6 == 0 else (19, 22, 25, 27, 30)
            return 2, deck + rim
        if s == 8 or x in (-16, 3):
            return 2, deck + (33, 34, 35)
        depth = max(0, (59-(x+6)**2-2*y*y)//14)
        ore = (34, 38, 39, 35, 14)[(x*x+3*y+x*y) % 5]
        return 2, deck + (33,)*depth + (ore if depth else 34,)
    if x >= 15:
        return 2, (2, 4, 22, 7 if 6 <= s <= 8 else 24, 29)
    if s >= 9:
        return 2, deck + (4, 5)
    glass = (3, 4, 5, 5) if x == 6 or y == 0 or s == 8 else (8, 9, 10, 11)
    beacon = (3, 14, 15) if x in (7, 8) and s in (5, 6) else ()
    return 2, deck + glass + (5, 6) + beacon


def _rigger(x, y):
    s = abs(y)
    if s >= 11:
        # Rounded track ends, five exposed rollers and individual tread plates.
        r = isqrt(10-max(0, abs(x)-17)**2)
        track = []
        for dz in range(-r, r+1):
            d = ((x+3) % 7-3)**2 + dz*dz
            if s == 15 and d <= 4:
                track.append(35 if d <= 1 else 4)
            else:
                track.append(34 if abs(dz) == r and x % 2 else 32)
        return 3-r, track
    if abs(x) > 18 or abs(x)+s > 27:
        return EMPTY
    deck = (2, 3, 4, 20, 23, 26, 29)
    # Fold the boom back alongside itself. The beams span open slots, so
    # the underside stays visible without introducing gaps in any column.
    pivot = (x-11)**2 + (y+3)**2
    if pivot <= 12:
        return 15, (3, 12, 14, 15, 4 if pivot <= 4 else 14)
    if -14 <= x <= 11 and -6 <= y <= -4:
        arm = (12, 14, 14, 15 if x % 6 else 3)
        if x <= -10:
            return 2, deck + (3, 4, 4, 5) + arm
        return 13 + (x+14)//7, arm
    if -7 <= x <= 11 and -2 <= y <= 0:
        if x <= -6:
            return 9, (3, 14, 3, 2, 4, 5, 6)
        return 12 + (x+7)//5, (3, 34, 35, 6)
    if x <= -10:
        return 2, deck + (3, 4, 5, 2 if x % 2 and s <= 7 else 5)
    if x >= 8 and 2 <= y <= 9:
        pane = (4, 4, 5) if x in (8, 13) else (8, 10, 11)
        return 2, deck + (4,) + pane + (5, 6)
    if s >= 9 and abs(x) >= 6:
        return 2, deck + (3, 14 if (x+y) % 6 < 3 else 2)
    return 2, deck + (5 if s in (1, 7) else 4,)


def _skiff(x, y):
    s = abs(y)
    beam = min(7, (24-x)//2, (x+24)//2)
    if s > beam:
        # Two swept foils with narrow runners below the outboard struts.
        d = min(abs(x+11+s//2), abs(x-13+s//2))
        if d <= 1:
            return (0, (3, 4, 21, 24, 28, 6)) if s >= 10 else (4, (23, 29))
        if d <= 4 and s >= 10:
            return 0, (3, 5)
        return EMPTY
    hull = (2, 3, 4, 20, 25, 29, 6)
    bottom = 2 + s//3
    body = hull[bottom:]
    if x <= -16 and s >= 2:
        return bottom, body + (8, 11 if x == -16 else 3, 5)
    if -13 <= x <= -6 and s <= 4:
        cabin = (3, 22, 8, 10, 11, 5, 6)
        return bottom, body + cabin + ((14,) if x == -12 and s <= 1 else ())
    if x*x+y*y <= 32:
        return bottom, body + (3, 5)
    if s == beam or (x > 8 and s == (18-x)//2):
        return bottom, body + (28,)
    return bottom, body


def _turret(x, y):
    if abs(x)+abs(y) > 7:
        return EMPTY
    cover = (3, 21, 25, 30)
    if (x+2)**2+y*y <= 5:
        return 9, cover + (4, 6)
    if 1 <= x <= 3 and y in (-3, -2):
        return 9, cover + (9, 11)
    return 9, cover


def _barrel(x, y):
    if x < 6:
        return EMPTY
    if x <= 8:
        return 10, (3, 22, 28, 6)
    if x >= 18:
        return 10, (12, 2 if x == 20 and not y else 14, 14, 15)
    return (10, (3, 4, 5)) if abs(y) <= 1 else EMPTY


def _barge(x, y):
    s = abs(y)
    if s < 8:
        # The low loading ramp stops short of the two pontoon noses.
        if not -15 <= x <= 19:
            return EMPTY
        if x >= 14:
            return 1, (3, 4, 14 if s >= 6 and x % 4 < 2 else 34)
        stripe = s == 6 or (s <= 3 and x+s in (-6, -5, 5, 6))
        return 2, (2, 3, 7 if stripe else 34 if x % 4 else 33)
    if abs(x) + max(0, s-10) > 21:
        return EMPTY
    float_side = (32, 33, 3, 21, 25, 29, 30)
    if s == 13 and x % 9 <= 2:
        return 0, (32, 32, 33, 33, 34, 35, 35)
    # A pair of guarded lift fans flanks the open stern.
    fan = (x+14)**2 + (s-10)**2
    if fan <= 8:
        blades = 5 if x == -14 or s == 10 else 2
        return 0, float_side + (3, 4, 4, 6 if fan > 4 else blades)
    if -6 <= x <= 5 and 8 <= y <= 12:
        return 0, float_side + (4, 8, 9, 11, 5, 6)
    if x >= 17:
        return 0, float_side + (11 if y > 0 else 13,)
    return 0, float_side + (5 if x % 6 == 0 else 26,)


def parts():
    """Names, X/Y dimensions, base Z, height and column functions."""
    return (
        ("HAULER", 43, 29, 0, 16, _hauler),
        ("RIGGER", 41, 31, 0, 20, _rigger),
        ("SKIFF", 47, 25, 0, 15, _skiff),
        ("SKIFFTUR", 11, 9, 9, 6, _turret),
        ("SKIFFBARL", 41, 5, 10, 4, _barrel),
        ("BARGE", 43, 27, 0, 13, _barge),
    )


def fleet():
    """Return six matching, single-layer model and animation pairs."""
    files = {}
    colors = palette()
    for part in parts():
        name = part[0]
        files[name + ".VXL"], files[name + ".HVA"] = voxel_part(*part, colors_table=colors)
    return files
