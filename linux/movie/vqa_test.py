#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate VQA clips in several sizes, including LCW, a palette, PCM and ADPCM tracks."""
import os
from pathlib import Path
from struct import pack
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from preview_test import mix  # noqa: E402
from font.font_test import font, glyphs  # noqa: E402


def chunk(tag, data):
    return tag + pack(">I", len(data)) + data + bytes(len(data) % 2)


def lcw(data):
    # Unmodified runs of up to 63 bytes, then end of data.
    encoded = bytearray()
    for i in range(0, len(data), 63):
        block = data[i:i+63]
        encoded.append(0x80 | len(block))
        encoded.extend(block)
    encoded.append(0x80)
    return encoded


def clip(count=6, *, palette=False, packed=False, runs=False, audio=None, preload=False, width=16, height=16, quadrants=False):
    flags = (0 if palette else 16) | int(bool(audio))
    rate, channels, bits = {
        None: (0, 0, 0), "pcm": (15000, 1, 8), "zap": (15000, 1, 8),
        "adpcm": (22050, 1, 16), "stereo": (44100, 2, 16),
    }[audio]
    entries = (0, 1, 2, 255) if palette else (0x7c00, 0x03e0, 0x001f, 0x7fff)
    table = b"".join(pack("<B" if palette else "<H", c)*16 for c in entries)
    frames = []
    for i in range(count):
        frame = b""
        if i == 0:
            if palette:
                colours = bytes([63,0,0, 0,63,0, 0,0,63]) + bytes(252*3) + bytes([63,63,63])
                frame += chunk(b"CPL0", colours)
            frame += chunk(b"CBFZ", lcw(table)) if packed else chunk(b"CBF0", table)
        if runs:
            frame += chunk(b"VPTR", pack("<HH", 0x2004, i%4)*4)
        else:
            blocks = (width//4) * (height//4)
            if quadrants:
                indices = bytes(((y >= height//8)*2 + (x >= width//8) + i) % 4
                                for y in range(height//4) for x in range(width//4))
            else:
                indices = bytes([i%4])*blocks
            pointers = indices + bytes(blocks)
            frame += chunk(b"VPTZ", lcw(pointers)) if packed else chunk(b"VPT0", pointers)
        samples = b""
        if audio and (not preload or i == 0):
            # A VQA may store several frames of sound in its first chunk.
            indices = range(count) if preload else (i,)
            if audio == "adpcm":
                data = b"".join(bytes([0x77 if j%2 else 0xff]) * (rate//30) for j in indices)
                samples = chunk(b"SND2", data)
            elif audio == "stereo":
                data = b"".join(pack("<h", 7000 if j%2 else -7000) * (2*rate//15) for j in indices)
                samples = chunk(b"SND0", data)
            elif audio == "zap":
                # One literal and 999 repetitions per frame.
                data = b"".join(bytes([0x80, 160 if j%2 else 90] + [0xff]*15 + [0xe6]) for j in indices)
                samples = chunk(b"SND1", pack("<HH", 1000*len(indices), len(data)) + data)
            else:
                data = b"".join(bytes([160 if j%2 else 90]) * (rate//15) for j in indices)
                samples = chunk(b"SND0", data)
        frames.append(samples + chunk(b"VQFR", frame))
    # Version 2 counts bytes, version 3 counts blocks of 256 bytes.
    largest = max(map(len, frames), default=0)
    limit = largest if palette else (largest + 255) // 256
    # 42 bytes on disk, including the two unaligned 32-bit fields.
    header = pack("<5H4B6H2BH4B2I", 2 if palette else 3, flags, count, width, height,
                  4, 4, 15, 0 if packed else count, 256 if palette else 0, len(entries), 0, 0, limit,
                  rate, channels, bits, 0, 0, 0,
                  int(not palette), 0, len(lcw(table) if packed else table), 0)
    body = b"WVQA" + chunk(b"VQHD", header)
    offset = 8 + len(body) + 8 + 4*count
    offsets = []
    for i, data in enumerate(frames):
        key = (0xc0000000 if palette else 0x80000000) if i == 0 else 0
        offsets.append(key | (offset // 2))
        offset += len(data)
    return chunk(b"FORM", body + chunk(b"FINF", pack(f"<{count}I", *offsets)) + b"".join(frames))


def exercise(test, game, bink=False):
    with tempfile.TemporaryDirectory(prefix="ra2 vqa ") as tmp:
        root = Path(tmp)
        for name, data in {
            "empty": b"", "bad": b"Invalid movie", "short": clip()[:70],
            "trim": clip(30)[:-64], "test": clip(), "packed": clip(packed=True),
            "pal": clip(palette=True), "vptr": clip(runs=True),
            "long": clip(30, audio="pcm"), "audio": clip(audio="pcm"),
            "adpcm": clip(audio="adpcm"), "stereo": clip(audio="stereo"),
            "zap": clip(audio="zap", preload=True), "prepcm": clip(audio="pcm", preload=True),
            "preima": clip(audio="adpcm", preload=True),
        }.items():
            (root / (name + ".vqa")).write_bytes(data)
        (root / "Screen.vqa").write_bytes(clip(width=320, height=200, audio="adpcm"))
        (root / "FullPal.vqa").write_bytes(clip(width=320, height=200, palette=True))
        # Sample all four edges after shrinking, including 8-bit palette frames.
        sizes = {"wide.vqa": (864, 432, "800x400 at 0,100"), "tall.vqa": (432, 864, "300x600 at 250,0"),
                 "large.vqa": (960, 540, "800x450 at 0,75")}
        for name, (w, h, _) in sizes.items():
            (root / name).write_bytes(clip(count=3, width=w, height=h, palette=name == "tall.vqa", quadrants=True))
        (root / "Caption.vqa").write_bytes(clip(packed=True))
        (root / "Rows.vqa").write_bytes(clip(count=30))
        # Letterbox on the 320x200 game surface. The first caption sits in
        # the empty strip, so drawing only the movie rectangle will clip it.
        (root / "Letter.vqa").write_bytes(clip(count=3, width=640, height=240))
        (root / "LetterEnd.vqa").write_bytes(clip(count=6, width=640, height=240))
        (root / "Game.fnt").write_bytes(font(glyphs))
        (root / "subtitlemd.txt").write_text(
            'BeginMovie CAPTION\n'
            '<Time=00:00:00:00, Duration=00:00:00:12, Position=23:Center, Color=255:0:0, Text="中A">\n'
            '<Time=00:00:00:12, Duration=00:00:01:00, Position=23:Center, Color=0:255:0, Text="文">\n'
            'EndMovie\nBeginMovie Rows\n'
            '<Time=00:00:00:00, Duration=00:00:01:00, Position=3:Center, Color=255:0:0, Text="中A">\n'
            '<Time=00:00:00:00, Duration=00:00:00:50, Position=10:Center, Color=0:255:0, Text="文">\n'
            '<Time=00:00:01:25, Duration=00:00:00:75, Position=3:Center, Color=255:0:0, Text="中A">\n'
            '<Time=00:00:01:50, Duration=00:00:00:25, Position=3:Center, Color=0:255:0, Text="文">\n'
            'EndMovie\nBeginMovie Letter\n'
            '<Time=00:00:00:00, Duration=00:00:02:00, Position=23:Center, Color=0:255:0, Text="中A">\n'
            'EndMovie\nBeginMovie LetterEnd\n'
            '<Time=00:00:00:00, Duration=00:00:00:14, Position=23:Center, Color=0:255:0, Text="中A">\n'
            'EndMovie', encoding="utf-16le")
        (root / "Movmd03.mix").write_bytes(mix({"INTRO.VQA": clip(packed=True)}))
        env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy",
                   SDL_RENDER_DRIVER="software", HOME=tmp, XDG_CONFIG_HOME=tmp,
                   RA2_CONFIG_READONLY="1")
        command = [test]
        from movie_test import external_files, nested_movie, sample
        if bink:
            (root / "sync.bik").write_bytes(sample(audio=True, sync=True))
            command.append("--bink")
        subprocess.run(command, env=env, cwd=root, timeout=35, check=True)
        (root / "Game.fnt").unlink()
        nested_movie(game, root, env, "INNER.VQA", clip(packed=True, audio="pcm"),
                     "VQMovieHandle 16x16, 6 frames")
        external_files(game, root, env, ".VqA", (root / "wide.vqa").read_bytes())
        # Ignore a matching file in the game directory if the selected
        # file is missing, but obtain captions there for a valid movie.
        with tempfile.TemporaryDirectory() as tmp:
            external = Path(tmp) / "CaPtIoN.VQA"
            external.write_bytes(clip())
            result = subprocess.run([game, "--movie", external], env=env, cwd=root, timeout=10, check=True,
                                    stdout=subprocess.PIPE, text=True)
            assert "ra2: 2 movie captions" in result.stdout, result.stdout
        for name, (_, _, expected) in sizes.items():
            result = subprocess.run([game, "--movie", name], env=env, cwd=root, timeout=10, check=True,
                                    stdout=subprocess.PIPE, text=True)
            assert "ra2: picture " + expected in result.stdout, result.stdout
        for name in ("PAL.VQA", "caption.vqa", "audio.vqa", "vptr.vqa", "intro.vqa", "empty.vqa",
                     "missing.vqa", "trim.vqa"):
            args = [game, "--movie", name]
            if name == "intro.vqa":
                args.insert(1, "--self-test")
            result = subprocess.run(args, env=env, cwd=root, timeout=10,
                                    capture_output=True, text=True)
            log = result.stdout + result.stderr
            failure = name in ("empty.vqa", "missing.vqa", "trim.vqa")
            label = ("incomplete VQA" if name == "trim.vqa" else "could not open VQA" if failure
                     else "VQMovieHandle 16x16, 6 frames")
            if (result.returncode != int(failure) or label not in log or
                    "Sanitizer" in log or "runtime error:" in log):
                raise AssertionError(f"{name}, status {result.returncode}: {log}")


if __name__ == "__main__":
    exercise(*(Path(arg).resolve(strict=True) for arg in sys.argv[1:3]), bink=sys.argv[3:] == ["1"])
