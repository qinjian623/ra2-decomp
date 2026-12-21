# SPDX-License-Identifier: GPL-3.0-or-later
"""Original industrial buildings for the Linux trial's indexed SHP tests."""
from math import isqrt

from outpost_art import Drawing

W, H = 352, 280
CELL = 15


class Site(Drawing):
    """Keep the back corner of every foundation at the centre of the SHP."""
    def __init__(self):
        self.body, self.shadow = bytearray(W * H), bytearray(W * H)

    def rect(self, x, y, w, h, color, cast=False):
        assert 0 <= x <= x+w <= W and 0 <= y <= y+h <= H
        pixels = self.shadow if cast else self.body
        line = bytes([color]) * w
        for row in range(y, y+h):
            start = row * W + x
            pixels[start:start+w] = line

    def box(self, x, y, w, d, z, h, top, left=5, right=4):
        u, v = W//2 + 2*(x-y), H//2 + x+y
        for k in range(-d, w):
            edge = min(2*w-k, 2*d+k)
            length = edge - abs(k)
            col = u + 2*k
            self.rect(col, v+edge-z-h, 2, h, left if k < w-d else right)
            self.rect(col, v+abs(k)-z-h, 2, length, top)
            self.rect(col+4+(z+h)//3, v+abs(k)+3, 2, length, 1, True)

    def stack(self, x, y, z, h, r, closed=False):
        # Turned steel, two reinforcing collars and a painted conical cap.
        u, v = W//2 + 2*(x-y), H//2 + x+y-z-h
        self.oval(u+4+(z+h)//3, v+z+h+3, r, r//2, 1, True)
        for i in range(-r, r+1):
            row = v + isqrt(r*r-i*i)//2
            tone = (i+r)*8//(2*r+1)
            self.rect(u+i, row, 1, h, (3, 5, 7, 6, 5, 4, 3, 2)[tone])
            for offset in (4, h-7):
                self.rect(u+i, row+offset, 1, 5, (18, 23, 30, 28, 26, 23, 20, 17)[tone])
                self.rect(u+i, row+offset+5, 1, 1, 3)
        self.oval(u, v, r+1, r//2+1, 3)
        self.oval(u, v-2, r+1, r//2+1, 6)
        if closed:
            for n in range(0, r-3, 2):
                self.oval(u, v-3-n//2, r-n, (r-n)//2, 20+n//2)
            self.oval(u, v-3-r//2, 4, 2, 7)
        else:
            self.oval(u, v-2, r-2, (r-2)//2, 2)


def _frame(s, x, y, w, d, step):
    # Floor beams, columns, then the two levels of tie beams.
    for i in (x, x+w-2):
        s.box(i, y, 2, d, 5, 2, 6)
    if step:
        h = 12 * step
        for i in (x, x+w-2):
            for j in (y, y+d-2):
                s.box(i, j, 2, 2, 7, h, 7, 6, 3)
            s.box(i, y, 2, d, 7+h, 2, 6, 28, 21)
        for j in (y, y+d-2):
            s.box(x, j, w, 2, 7+h, 2, 7, 25, 18)
            if step == 2:
                s.box(x, j, w, 2, 19, 1, 6, 4, 3)


def _works(s, step, damaged):
    # Three skylit sawtooth bays. Twin rails run out through the end door.
    for y in (16, 29):
        s.box(57, y, 16, 2, 5, 1, 2)
        s.box(57, y, 16, 1, 6, 1, 6)
    if step < 3:
        for x in (5, 23, 41):
            _frame(s, x, 5, 18, 34, step)
        return
    s.box(5, 5, 54, 34, 5, 26, 4, 5, 3)
    for x in range(6, 59, 6):
        s.box(x, 39, 4, 1, 13, 11, 6, 32 if damaged else 9, 3)
        s.box(x, 39, 3, 1, 19, 3, 36, 4 if damaged else 11, 3)
        s.box(x+4, 39, 1, 2, 5, 26, 7, 6, 4)
    for x in (5, 23, 41):
        if step == 3 or (step == 4 and x == 41):
            s.box(x, 5, 2, 34, 31, 2, 6, 26, 21)
            continue
        for i in range(18):
            broken = damaged and x == 23 and i > 6
            h = (1+i % 4) if broken else 3+2*i//3
            s.box(x+i, 5, 1, 34, 31, h, 33 if broken else 5, 32 if broken else 23+i//3, 3)
            for y in (6, 21, 37):
                s.box(x+i, y, 1, 1, 31+h, 1, 7)
        if not (damaged and x == 23):
            for y in range(7, 38, 6):
                s.box(x+17, y, 1, 4, 36, 7, 7, 4, 8 if damaged else 10)
            s.box(x+17, 5, 1, 34, 45, 1, 7, 30, 6)
    if step == 5:
        for y, h in ((12, 55), (24, 25 if damaged else 41)):
            s.stack(11, y, 38, h, 7)
    s.box(59, 11, 2, 24, 5, 23, 6, 4, 2)
    for z in range(11, 27, 3):
        s.box(61, 13, 1, 20, z, 2, 4, 4, 33 if damaged else 5)
    s.box(58, 10, 6, 26, 28, 3, 7, 27, 21)
    for y in (11, 33):
        s.box(62, y, 1, 2, 24, 3, 7, 14, 13 if damaged else 15)
    if damaged:
        s.scorch(196, 163)


def _plant(s, step, damaged):
    # A high separator and two satellite vessels feed a stepped ore belt.
    if step < 3:
        _frame(s, 5, 5, 32, 32, step)
        _frame(s, 25, 24, 18, 10, step)
        return
    s.box(5, 5, 32, 32, 5, 15, 3)
    for x in range(6, 35, 5):
        s.box(x, 37, 3, 1, 11, 6, 7, 8 if damaged else 10, 3)
    s.box(4, 4, 34, 34, 20, 3, 6, 25, 19)
    s.box(6, 6, 30, 30, 23, 1, 4)
    if step >= 4:
        for x, y, h, r in ((13, 12, 66, 18), (29, 12, 42, 14), (13, 29, 33, 13)):
            if damaged and x == 29:
                h = 19
            s.stack(x, y, 24, h if step == 5 else h//2, r, step == 5)
    for i in range(18):
        s.box(25+i, 24, 1, 10, 23-i, 2, 3 if i % 3 else 5, 4, 2)
        for y in (24, 33):
            s.box(25+i, y, 1, 1, 25-i, 2, 7, 26, 19)
        if step == 5 and i % 4 == 1:
            s.box(25+i, 26+i % 3, 2, 3, 25-i, 3, 38, 14, 12)
    if damaged:
        s.scorch(210, 126)


def _dock(s, step, damaged):
    # Leave the centre and forward end clear so the water shows through.
    if step < 3:
        for y in (3, 36):
            _frame(s, 10, y, 17, 6, step)
        return
    level = (37, 55, 73)[step-3] - (14 if damaged else 0)
    for y in (4, 37):
        for x in (12, 22):
            s.box(x, y, 3, 4, 5, level-5, 6, 5, 3)
            for z in range(12, level-2, 12):
                s.box(x, y, 3, 4, z, 2, 6, 26, 20)
        s.box(10, y-1, 17, 6, level, 4, 7, 26, 20)
    if step >= 4:
        # Open lattice bridge with a suspended block and J-shaped hook.
        for z in (level+3, level+16):
            s.box(15, 3, 6, 39, z, 3, 7, 26, 20)
        for i in range(39):
            z = level+5+2*abs(i % 10-5)
            s.box(19, i+3, 2, 1, z, 3, 6, 5, 4)
        if step == 5 and not damaged:
            s.box(14, 20, 9, 6, level+19, 4, 6, 27, 20)
            for y in (21, 24):
                s.box(21, y, 1, 1, 36, level-33, 3, 3, 2)
            s.box(20, 20, 3, 6, 31, 6, 7, 15, 14)
            s.box(21, 23, 1, 1, 22, 9, 3, 4, 2)
            s.box(21, 20, 1, 4, 21, 2, 5, 4, 2)
            s.box(21, 20, 1, 1, 22, 3, 6, 4, 2)
        s.box(14, 32, 10, 9, level-13, 13, 6, 9, 8)
        for i in (15, 20):
            s.box(i, 41, 3, 1, level-8, 6, 6, 32 if damaged else 11, 4)
        if damaged:
            s.scorch(136, 131)


def _draw(role, step, damaged):
    draw = {"Works": _works, "Plant": _plant, "Dock": _dock}[role]
    s = Site()
    width = CELL * (5 if role == "Works" else 3)
    depths = ((2, 2, 8, 41), (10, 2, 33, 8), (10, 35, 33, 8)) if role == "Dock" else (
        (1, 1, width-2, 3*CELL-2),)
    for x, y, w, d in depths:
        s.box(x, y, w, d, 0, 4, 5, 3, 2)
        s.box(x+1, y+1, w-2, d-2, 4, 1, 4)
        for i in range(x+1, x+w-2, 6):
            s.box(i, y+d-1, 2, 1, 2, 2, 6, 14, 12)
        for j in (y+1, y+d-3):
            s.box(x+w-3, j, 2, 2, 4, 3, 15, 13, 12)
    draw(s, step, damaged)
    return s


def industry(role, damaged):
    return _draw(role, 5, damaged)


def build_industry(role, step):
    if type(step) is not int or step not in range(6):
        raise ValueError("construction step must be 0 to 5")
    return _draw(role, step, False)
