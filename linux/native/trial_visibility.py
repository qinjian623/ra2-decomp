# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate alpha masks for the engine's 60x30 diamond cells."""
from math import hypot
from mission_art import shapes

# One set of dark neighbours per frame of Tactical::Cell_Shadow.
# Bits 7, 1, 3 and 5 are the four edges. The other bits are corners.
MASKS = (0, 128, 2, 130, 8, 136, 10, 138, 32, 160, 34, 162, 40, 168, 42, 170,
         132, 18, 146, 72, 74, 33, 164, 41, 144, 66, 9, 36, 148, 82, 73, 37,
         64, 1, 4, 16, 65, 5, 20, 80, 69, 21, 84, 81, 68, 17, 85)


def stencils():
    # The same diamond as the TMP ground tile. 0xfe leaves the adjacent
    # cell's alpha buffer intact. 127 gives the unmodified scene brightness.
    images = [bytearray([0xfe]) * 1800 for _ in MASKS]
    for row in range(29):
        margin = 2 * abs(row - 14)
        for col in range(margin, 60 - margin):
            x, y = (col + .5) / 60 - .5, (row + 1) / 30
            u, v = y + x, y - x
            distances = (hypot(1-u, v), 1-u, hypot(1-u, 1-v), 1-v,
                         hypot(u, 1-v), u, hypot(u, v), v)
            for i, mask in enumerate(MASKS):
                d = min((r for k, r in enumerate(distances) if mask & (1 << k)), default=1.)
                t = 0. if i == 15 else min(1., d * 2.2)
                images[i][row * 60 + col] = round(127 * t * t * (3 - 2*t))
    return images


def visibility(root, fog=False):
    path = root / "rulesmd.ini"
    rules = path.read_bytes()
    if b"Shroud=no" not in rules:
        raise ValueError("missing trial visibility settings")
    path.write_bytes(rules.replace(b"Shroud=no", b"Shroud=yes\r\nFogOfWar=" + (b"yes" if fog else b"no")))
    images = stencils()
    (root / "SHROUD.SHP").write_bytes(shapes(60, 30, images))
    if fog:
        # The engine combines two passes in fog mode. The first darkens
        # unexplored terrain, the second dims areas outside current sight.
        levels = bytes(64 + i//2 if i <= 127 else i for i in range(256))
        (root / "FOG.SHP").write_bytes(shapes(60, 30, [img.translate(levels) for img in images]))
