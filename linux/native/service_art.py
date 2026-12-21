# SPDX-License-Identifier: GPL-3.0-or-later
"""Original two-cell service buildings for the outpost sample palette."""
from outpost_art import Drawing, W, H

X, Y = W // 2, H // 2 + 30  # centre of the foundation at ground level


def _hall(s, roof, damaged):
    s.box(4, 4, 22, 22, 5, roof-8, 4, 6, 35)
    for i in range(6, 24, 4):
        light = 32 if damaged and i > 14 else 10
        s.box(i, 26, 3, 1, roof-10, 5, 7, light, 3)
        s.box(26, i, 1, 3, roof-10, 5, 5, 3, 9 if light == 10 else 32)
    s.box(3, 3, 24, 24, roof-3, 3, 7, 27, 21)
    s.box(4, 4, 22, 22, roof, 0, 4)


def _power(s, damaged):
    _hall(s, 18, damaged)
    # Two ribbed glass heat exchangers. The taller one loses its top.
    for x, height in ((X-19, 36), (X+19, 22 if damaged else 49)):
        broken = damaged and x > X
        base = Y-22
        top = base-height
        s.oval(x+4+(18+height)//3, base+21, 15, 7, 1, True)
        s.oval(x, base, 15, 7, 3)
        s.rect(x-15, top, 31, height, 3)
        for dx, drop in ((-12, 4), (-6, 6), (0, 7), (6, 6), (12, 4)):
            s.rect(x+dx-2, top+drop+5, 4, height-9, 32 if broken else 10 if dx < 0 else 9)
            if not broken:
                s.rect(x+dx-2, top+drop+6, 1, height-12, 11)
        for dy, r, ink in ((4, 16, 19), (2, 16, 28), (0, 16, 6), (0, 12, 2), (0, 8, 12 if broken else 11)):
            s.oval(x, top+dy, r, r//2, ink)
    return X+19, top


def _watch(s, damaged):
    # Open truss legs below a glazed lookout and a swivelling searchlight.
    s.box(6, 6, 18, 18, 5, 4, 5, 26, 21)
    for x in (8, 19):
        for y in (8, 19):
            s.box(x, y, 3, 3, 9, 34, 6, 5, 3)
    for i in range(11):
        s.box(9+i, 21, 2, 1, 13+2*i, 4, 5, 4, 2)
        s.box(21, 9+i, 1, 2, 13+2*i, 4, 5, 4, 3)
    s.box(6, 6, 18, 18, 43, 4, 6, 27, 20)
    s.box(8, 8, 14, 14, 47, 9, 4, 10, 32 if damaged else 9)
    for i in (8, 12, 16, 20):
        s.box(i, 22, 1, 1, 47, 9, 6, 3, 2)
        s.box(22, i, 1, 1, 47, 9, 6, 3, 2)
    s.box(6, 6, 18, 18, 56, 3, 7, 27, 21)
    s.box(11, 11, 7, 7, 59, 6, 5, 4, 3)
    if not damaged:
        s.box(9, 11, 14, 6, 65, 9, 6, 4, 2)
        s.oval(X+18, Y-63, 7, 8, 2)
        s.oval(X+18, Y-63, 5, 6, 15)
        s.oval(X+17, Y-65, 3, 3, 7)
    return X+3, Y-64


def _pad(s, damaged):
    _hall(s, 16, damaged)
    s.box(4, 4, 8, 8, 16, 14, 6, 10, 9)
    s.box(3, 3, 10, 10, 30, 2, 7, 27, 21)
    for r, ink in ((40, 2), (37, 25), (33, 7), (30, 3)):
        s.oval(X, Y-16, r, r//2, ink)
    for x in (9, 19):
        s.box(x, 9, 2, 12, 16, 0, 7)
    s.box(11, 14, 8, 2, 16, 0, 7)
    for x, y in ((4, 24), (24, 4), (24, 24)):
        s.box(x, y, 2, 2, 16, 5, 6, 4, 2)
        s.box(x, y, 2, 2, 21, 3, 7, 15, 14)
    return X+19, Y-17


def _revenue(s, damaged):
    _hall(s, 25, damaged)
    # A barred gate, stepped vault roof and large upright brass token.
    s.box(10, 26, 10, 1, 5, 15, 15, 2, 3)
    for x in range(11, 20, 2):
        s.box(x, 27, 1, 1, 5, 14, 7, 38, 34)
    for i in range(3):
        r = 9-2*i
        s.box(15-r, 15-r, 2*r, 2*r, 25+5*i, 5, 6, 35, 33)
        s.box(15-r, 15-r, 2*r, 2*r, 29+5*i, 1, 7, 15, 39)
    s.box(10, 13, 10, 4, 40, 5, 5, 27, 21)
    y = Y-54 if damaged else Y-58
    s.oval(X+23, Y+3, 14, 7, 1, True)
    for r, ink in ((15, 2), (13, 39), (11, 15), (9, 33 if damaged else 14)):
        s.oval(X, y, r, r, ink)
    for dy in range(-6, 7):
        w = 4-abs(dy)//2
        s.rect(X-w, y+dy, 2*w+1, 1, 7)
    return X-10, y+7


def _clinic(s, damaged):
    _hall(s, 23, damaged)
    s.box(11, 26, 8, 1, 5, 14, 6, 8, 3)
    s.box(10, 24, 10, 5, 18, 2, 7, 10, 9)
    s.box(5, 5, 12, 20, 23, 12, 7, 6, 5)
    for y in (6, 11, 16, 21):
        s.box(17, y, 1, 3, 26, 6, 7, 4, 10)
        s.box(19, y, 5, 3, 23, 2, 37, 9, 8)
    s.box(4, 4, 14, 22, 35, 3, 7, 27, 20)
    s.box(8, 12, 6, 4, 38, 9, 5, 5, 3)
    # The aqua heart is independent of the owner's colour.
    x, y = X-6, Y-66
    s.oval(x+24, Y-2, 12, 6, 1, True)
    for r, ink in ((8, 2), (7, 7), (5, 34 if damaged else 10)):
        for dx in (-5, 5):
            s.oval(x+dx, y, r, r, ink)
        for dy in range(r+5):
            w = r+5-dy
            s.rect(x-w, y+dy, 2*w+1, 1, ink)
    return X+17, Y-26


def _garage(s, damaged):
    # Overhead lifting beam with a hanging amber hook above the open bay.
    for x in (4, 22):
        s.box(x, 4, 4, 4, 5, 42, 5, 4, 3)
    s.box(3, 3, 24, 6, 47, 6, 6, 27, 20)
    for x in range(5, 25, 4):
        s.box(x, 9, 2, 1, 48, 4, 5, 15, 33)
    if not damaged:
        s.box(14, 5, 5, 5, 43, 6, 7, 14, 13)
        s.rect(X+17, Y-49, 2, 13, 2)
        s.oval(X+18, Y-36, 4, 4, 15)
        s.oval(X+20, Y-37, 2, 2, 3)
    s.box(4, 9, 22, 16, 5, 16, 5, 34, 4)
    s.box(7, 25, 16, 1, 5, 15, 4, 2, 3)
    for z in range(18, 7 if damaged else 15, -2):
        s.box(7, 26, 16, 1, z, 1, 5, 34, 3)
    for x in (5, 23):
        s.box(x, 25, 2, 2, 7, 12, 6, 15, 14)
    for y in (10, 15, 20):
        s.box(26, y, 1, 4, 11, 6, 6, 4, 10)
        s.box(7, y, 16, 2, 21, 1, 35, 4, 3)
    s.box(3, 24, 24, 3, 21, 3, 6, 27, 20)
    return X+12, Y-26


def service(role, damaged):
    draw = {"Power": _power, "Watch": _watch, "Pad": _pad, "Revenue": _revenue,
            "Clinic": _clinic, "Garage": _garage}
    s = Drawing()
    fire = draw[role](s, damaged)
    if damaged:
        s.scorch(*fire)
    return s
