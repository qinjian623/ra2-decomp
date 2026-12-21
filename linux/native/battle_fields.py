# SPDX-License-Identifier: GPL-3.0-or-later
"""Coordinates shared by the base battle generator and the setup dialog."""
from math import sin
from typing import NamedTuple


class Layout(NamedTuple):
    width: int
    height: int
    starts: tuple
    ore: tuple
    lake_ore: tuple
    bays: tuple

    def deposits(self, players, lake):
        return (self.lake_ore if lake else self.ore[0], *self.ore[1:players + 1])

    def water(self):
        return {(x, y) for left, top, right, bottom in self.bays
                for x in range(left, right + 1) for y in range(top, bottom + 1)}

    def road(self):
        stop = 32 if self is SMALL else 68
        return [(x, y) for x in range(8, stop) for y in range(8, stop)
                if self.width + 2 <= x+y <= (60 if self is SMALL else 126)
                and abs(x - y - round(2 * sin((x+y) * .26))) <= 1]


SMALL = Layout(24, 36,
               ((17, 19), (37, 37), (31, 20), (20, 32)),
               ((23, 23), (29, 34), (39, 39), (35, 24), (23, 37)), (17, 24),
               ((22, 22, 33, 33), (20, 20, 24, 25), (32, 30, 34, 34)))
# Each starting area has room to deploy, a six-cell mine and a nearby
# stretch of water large enough for a shipyard. Leave roads between bays.
LARGE = Layout(40, 52,
               ((29, 31), (64, 64), (61, 34), (34, 61), (45, 26), (26, 45), (69, 49), (49, 69)),
               ((47, 47), (26, 35), (60, 68), (61, 29), (29, 61),
                (40, 25), (24, 40), (67, 43), (43, 67)), (39, 33),
               ((37, 37, 57, 57), (32, 32, 38, 38), (56, 56, 61, 61),
                (55, 36, 59, 39), (36, 55, 39, 59), (43, 29, 47, 38), (29, 43, 38, 47),
                (56, 47, 66, 51), (47, 56, 51, 66)))


def layout(players):
    if not 2 <= players <= len(LARGE.starts):
        raise ValueError("base battles require 2 to 8 players")
    return SMALL if players <= len(SMALL.starts) else LARGE


def strait():
    """Divide the two bases. The AI checks land and amphibious reachability."""
    sea = SMALL.water()
    # Include the unplayable border so the engine's land zones stay separate.
    for diagonal in range(54, 57):
        sea.update((x, diagonal - x) for x in range(1, diagonal)
                   if abs(2 * x - diagonal) < SMALL.width)
    return sea


RIVER_STARTS = ((49, 54), (66, 60))


def river_layout():
    # A half-turn about the centre of the deck exchanges the two banks.
    spans = {(x, y): (92 if x == 54 else 94 if x == 61 else 74+x % 4, y-56)
             for x in range(54, 62) for y in range(56, 59)}
    surfaces, tiles, ore = {}, [], {}
    for x in range(1, 115):
        for y in range(1, 115):
            if not (60 < x+y <= 168 and abs(x-y) < 60):
                continue
            u, v = (x, y) if x < 58 else (115-x, 114-y)
            surface = 0
            if u >= 55:
                surface = 1
            elif (28 <= u and abs(v-57-max(0, 43-u)//2) <= 1) or (u == 45 and 39 <= v < 56):
                surface = 2
            elif (u-33)**2 + 3*(v-43)**2 < 40 or 3*(u-36)**2 + (v-72)**2 < 42:
                surface = 3
            if (2*u-81)**2 + (2*v-105)**2 <= 10:
                ore[x, y] = 10
            if 47 <= u <= 49 and 68 <= v <= 69:
                ore[x, y] = 16+8
            surfaces[x, y] = surface
            local = 64 < x+y <= 166 and abs(x-y) < 56
            access = 4 if (x, y) in spans else 6 if surface in (0, 2) else 0
            tiles.append((x, y, 0, int(local) | access | ((30+surface) << 3)))
    return surfaces, tiles, ore, spans


def header():
    # Only the preview needs the coordinates in C++. Keep the user-editable
    # map settings and the values shown by the dialog in the same place.
    yield '#pragma once'
    yield '#include "landscape.h"'
    yield 'namespace ra2::game::fields {'
    for label, data in (("compact", SMALL), ("large", LARGE)):
        yield f'namespace {label} {{'
        yield f'constexpr int width = {data.width}, height = {data.height};'
        points = [("starts", data.starts), ("ore", data.ore), ("lake_ore", (data.lake_ore,)),
                  ("water", sorted(data.water())), ("road", data.road())]
        if data is SMALL:
            points.append(("strait", sorted(strait())))
        for key, rows in points:
            yield f'constexpr MapPoint {key}[] = {{'
            yield from (f'    {{{x},{y}}},' for x, y in rows)
            yield '};'
        yield '}'
    yield 'namespace river {'
    yield 'constexpr MapPoint starts[] = {'
    yield from (f'    {{{x},{y}}},' for x, y in RIVER_STARTS)
    yield '};'
    # Use the playable area and type indices from the actual map generator.
    yield 'struct Cell { unsigned char x, y, surface, bridge, ore; };'
    yield 'constexpr Cell ground[] = {'
    surfaces, tiles, ore, spans = river_layout()
    for x, y, _, flags in tiles:
        if flags & 1:
            xy = x, y
            yield f'    {{{x},{y},{surfaces[xy]},{int(xy in spans)},{ore.get(xy, 0)}}},'
    yield '};'
    yield '}'
    yield '}'


if __name__ == "__main__":
    from pathlib import Path
    import sys
    Path(sys.argv[1]).write_text("\n".join(header()) + "\n", encoding="ascii")
