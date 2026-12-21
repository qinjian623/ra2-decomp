#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Create two game font formats and a UTF-16 caption in a temporary game directory."""
import os
from pathlib import Path
from struct import pack
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "native"))
from startup_test import archive  # noqa: E402


# VC6 swprintf receives the player's UTF-16 name for these three messages.
match_labels = {
    "TXT_COMPUTER": "Computer", "TXT_VICTORIOUS": "Victory", "TXT_LOST": "Defeat",
    "TXT_PLAYER_DEFEATED": "%s was defeated", "TXT_LEFT_GAME": "%s left the game",
    "TXT_CONNECTION_LOST": "Lost connection to %s",
}


# Original test glyphs. Each scanline is stored most significant bit first.
glyphs = {
    " ": (3, [0] * 9),
    "?": (5, [14, 17, 1, 2, 4, 4, 0, 4, 0]),
    "A": (5, [4, 10, 17, 17, 31, 17, 17, 17, 0]),
    "B": (5, [30, 17, 17, 30, 17, 17, 17, 30, 0]),
    "X": (5, [17, 17, 10, 4, 4, 10, 17, 17, 0]),
    "\u3000": (6, [0] * 9),
    "中": (9, [16, 16, 511, 273, 273, 273, 511, 16, 16]),
    "文": (9, [16, 8, 511, 130, 68, 40, 16, 108, 387]),
}


def font(symbols, full=False):
    size = 1 + 9 * 2
    bitmaps = bytearray()
    ranges = []
    table = bytearray(2 * 65536)
    for i, ch in enumerate(symbols):
        code = ord(ch)
        table[code * 2:code * 2 + 2] = pack("<H", i + 1)
        if ranges and code == ranges[-1][2] + 1:
            ranges[-1][2] = code
        else:
            ranges.append([i, code, code])
        width, rows = glyphs[ch]
        bitmaps.append(width)
        bitmaps.extend(pack(">9H", *(r << (16 - width) for r in rows)))
    if full:
        return pack("<7I", 0x546E6F66, 9, 2, 9, 11, len(symbols), size) + table + bitmaps
    entries = b"".join(pack("<H2xII", *item) for item in ranges)
    header = pack("<9I", 0x744E6F46, 9, 2, 9, 11, len(ranges), size, 40, 40 + len(entries))
    return header + bytes(4) + entries + bitmaps


def animated_font(root):
    # Three frames per character, coloured red, green and blue. The low
    # byte of U+4E2D indexes the short dash, not the 9-pixel GAME.FNT glyph.
    count = 3 * (ord("A") - 32)
    header = bytearray(pack("<4H", 0, 5, 9, count))
    pixels = bytearray()
    for code in range(33, ord("A") + 1):
        width, rows = (3, [0, 0, 0, 0, 7, 0, 0, 0, 0]) if code == 45 else glyphs.get(chr(code), glyphs["?"])
        for color in (66, 67, 68):
            header += pack("<4HB11xI", 0, 0, width, 9, 0, 8 + count * 24 + len(pixels))
            pixels.extend(color if row & (1 << bit) else 0 for row in rows for bit in reversed(range(width)))
    (root / "FULLFNT3.SHP").write_bytes(header + pixels)
    palette = bytearray(768)
    palette[66*3:69*3] = bytes((63, 0, 0, 0, 63, 0, 0, 0, 63))
    (root / "SIDEFNT3.PAL").write_bytes(palette)


def strings(labels=((b"UI:Test", " A中文  B ", b"voice"), (b"Label", "A", None))):
    data = pack("<6I", 0x43534620, 3, len(labels), len(labels), 0, 9)
    for name, line, extra in labels:
        data += pack("<3I", 0x4C424C20, 1, len(name)) + name
        text = line.encode("utf-16le")
        data += pack("<II", 0x53545257 if extra else 0x53545220, len(text) // 2)
        data += bytes(c ^ 255 for c in text)
        if extra:
            data += pack("<I", len(extra)) + extra
    return data


def prepare(root):
    (root / "Game.fnt").write_bytes(font(glyphs))
    (root / "table.fnt").write_bytes(font(glyphs, full=True))
    (root / "sparse.fnt").write_bytes(font("中"))
    (root / "short.fnt").write_bytes(font(glyphs)[:-1])
    (root / "local.csf").write_bytes(strings())
    (root / "match.csf").write_bytes(strings([(k.encode("ascii"), v, None) for k, v in match_labels.items()]))
    (root / "short.csf").write_bytes(strings()[:-2])
    (root / "lang.mix").write_bytes(archive({"Pack.csf": strings(), "Pack.fnt": font(glyphs)}))
    (root / "subtitlemd.txt").write_text(
        'BeginMovie SAMPLE\r\n'
        '<Time=00:00:00:10, Duration=00:00:00:20, Position=2:Center, Color=255:0:0, Text="中A">\r\n'
        '<Time=00:00:00:30, Duration=00:00:00:20, Position=3:Right, Color=0:255:0, Text="文">\r\n'
        'EndMovie\r\n', encoding="utf-16")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="ra2 font ") as home:
        root = Path(home)
        prepare(root)
        if len(sys.argv) == 2:
            animated_font(root)
        if "--menu" in sys.argv:
            (root / "Game.fnt").unlink()
            (root / "Fonts.mix").write_bytes(archive({"GAME.FNT": font(glyphs)}))
            labels = strings([(b"GUI:ExitGame", "中A", None), (b"TXT_HIGH", "中", None),
                              (b"GUI:SinglePlayer", "&Play solo", None), (b"Name:TestMission", "Original Mission", None),
                              (b"TXT_NORMAL", "中文", None), (b"TXT_FAST", "文", None),
                              (b"TXT_FASTEST", "中", None)])
            (root / "Translation.mix").write_bytes(archive({"RA2MD.CSF": labels}))
        if "--movie" in sys.argv:
            sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "movie"))
            from movie_test import sample
            # Exercise a second UTF-16LE file without a BOM or leading comments.
            (root / "subtitlemd.txt").write_text(
                'BeginMovie\tCLIP\n'
                '<Time=00:00:00:00, Duration=00:00:00:12, Position=23:Center, Color=255:0:0, Text="中A">\n'
                '<Time=00:00:00:12, Duration=00:00:01:00, Position=23:Center, Color=0:255:0, Text="文">\n'
                'EndMovie', encoding="utf-16le")
            clip = bytearray(sample())
            clip[28:32] = pack("<I", 24)
            (root / "clip.bik").write_bytes(clip)
            (root / "unfinished.bik").write_bytes(clip[:16])
            (root / "radar.bik").write_bytes(clip)
        env = dict(os.environ, RA2_CONFIG_READONLY="1", SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy",
                   SDL_RENDER_DRIVER="software")
        binary = Path(sys.argv[1]).resolve()
        subprocess.run([binary, *sys.argv[2:3]], cwd=root, env=env, timeout=10, check=True)
        if sys.argv[2:3] == ["--menu"] and env.get("RA2_LANGUAGE") == "zh":
            # A Chinese desktop alone must keep the captions from the CSF.
            automatic = dict(env, LC_ALL="zh_CN.UTF-8")
            automatic.pop("RA2_LANGUAGE")
            subprocess.run([binary, "--menu"], cwd=root, env=automatic, timeout=10, check=True)
        if len(sys.argv) == 2:
            (root / "Game.fnt").unlink()
            subprocess.run([binary, "--empty"], cwd=root, env=env, timeout=5, check=True)
        if len(sys.argv) == 4:
            # Also exercise the public entry point with only the packaged files.
            if sys.argv[2] == "--menu":
                from landscape_test import terrain
                meta, _, grid, objects, details = terrain()
                (root / "中文.yrm").write_bytes(meta + grid + objects + details)
                (root / "Fonts.mix").rename(root / "LANGUAGE.MIX")
                (root / "Translation.mix").rename(root / "LANGMD.MIX")
                args = ["--menu"]
                if env.get("RA2_LANGUAGE") in ("zh", "en"):
                    args += ["--language", env["RA2_LANGUAGE"]]
                    env["RA2_LANGUAGE"] = "en" if env["RA2_LANGUAGE"] == "zh" else "zh"
            else:
                captions = (root / "subtitlemd.txt").read_bytes()
                (root / "LANGMD.MIX").write_bytes(archive({"GAME.FNT": font(glyphs), "subtitlemd.txt": captions}))
                (root / "MOVMD01.MIX").write_bytes(archive({"clip.bik": bytes(clip)}))
                for name in ("Game.fnt", "subtitlemd.txt", "clip.bik"):
                    (root / name).unlink()
                args = ["--movie", "clip.bik"]
            subprocess.run([Path(sys.argv[3]).resolve(), "--game-dir", root, "--self-test", *args],
                           cwd=root, env=env, timeout=30 if "--menu" in args else 10, check=True)
