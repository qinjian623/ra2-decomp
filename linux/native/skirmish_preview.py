# SPDX-License-Identifier: GPL-3.0-or-later
"""Draw a skirmish preview from the terrain and sites chosen by base_map.plan."""
from base64 import b64encode

from map_view_test import block
from mission_test import to_ini
from trial_overlays import HIGH_BRIDGES


def pack_preview(w, h, rgb):
    """MapPreviewClass reads this section before the first literal [Map]."""
    packed = b"".join(block(bytes(rgb[i:i + 8192])) for i in range(0, len(rgb), 8192))
    text = b64encode(packed).decode("ascii")
    rows = "".join(f"{i // 70 + 1}={text[i:i + 70]}\n" for i in range(0, len(text), 70))
    return to_ini(f"[Preview]\nSize=0,0,{w},{h}\n[PreviewPack]\n" + rows)


# Material IDs from skirmish_map.cpp, using the colours in base_dialog.cpp.
WATER = 0x34648C
ROCK = 0x60574E
LAND = {1: 0x9DC6D2, 6: 0x535452, 7: ROCK, 9: WATER, 10: 0xB2A378,
        11: 0x837560, 14: 0x667351}


def dialog_sections(dims, tiles, sites, ore, spans, extra=()):
    """Return a preview and a replacement [Header]. Leave gameplay [Waypoints] intact."""
    # The local rectangle spans four horizontal units per column. One
    # height step moves the projected centre up by one vertical unit.
    width, _, _, left, _, columns, _ = dims
    top = low = 2048
    bottom = high = -2048
    for x, y, z, flags in tiles:
        if flags & 1:
            top = min(top, x + y - z - 1)
            bottom = max(bottom, x + y - z + 1)
            low, high = min(low, z), max(high, z)
    if bottom <= top or columns <= 0:
        raise ValueError("no playable terrain for a skirmish preview")

    # Leave space for the engine's numbered start markers.
    pad = 6
    scale = min((145 - 2*pad) / (4*columns), (112 - 2*pad) / (bottom - top))
    w = 2*pad + round(4*columns * scale)
    h = 2*pad + round((bottom - top) * scale)
    pixels = [0x08151E] * (w*h)
    ranks = bytearray(w*h)
    markers = dict.fromkeys(sites)
    radius = int(scale + 0.5)

    def paint(u, v, ink, rank):
        # Keep narrow roads, ores and spans visible when several cells
        # share a pixel. A large field usually needs just one sample per cell.
        for row in range(max(0, v-radius), min(h, v+radius+1)):
            half = max(0, round(2 * (scale - abs(row - v))))
            for i in range(row*w + max(0, u-half), row*w + min(w, u+half+1)):
                if rank >= ranks[i]:
                    pixels[i], ranks[i] = ink, rank

    for x, y, z, flags in tiles:
        if not flags & 1:
            continue
        cell = x, y
        tile = (flags >> 3) - 30
        material = extra[tile][0] if 0 <= tile < len(extra) else 0
        span, _ = spans.get(cell, (0, 0))
        if span and span not in HIGH_BRIDGES:
            ink, rank = (WATER if span >= 100 else 0xC9AC86), 4
        elif cell in ore:
            ink, rank = (0x46E9CC if ore[cell] > 15 else 0xF5CC68), 3
        elif material in LAND:
            ink, rank = LAND[material], 2 if material in (6, 10, 11) else 1
        elif not flags & 4:
            ink, rank = ROCK, 1
        else:
            t = 115 * (z - low) // max(1, high - low)
            ink, rank = 0x255750 + t*0x010100 + t//2, 1

        u = pad + round(2 * (x - y + width - 2*left) * scale)
        v = pad + round((x + y - z - top) * scale)
        if cell in markers:
            markers[cell] = u, v
        paint(u, v, ink, rank)
        if span in HIGH_BRIDGES:
            # The ground or water remains visible beneath a raised bridge.
            deck = pad + round((x + y - z - 4 - top) * scale)
            paint(u, deck, 0xC9AC86, 4)

    header = f"[Header]\nStartX=0\nStartY=0\nWidth={w}\nHeight={h}\nNumberStartingPoints={len(sites)}\n"
    for n, site in enumerate(sites, 1):
        if markers[site] is None:
            raise ValueError("base site outside the preview area")
        u, v = markers[site]
        header += f"Waypoint{n}={u},{v}\n"
    return pack_preview(w, h, b"".join(p.to_bytes(3, "big") for p in pixels)), to_ini(header)
