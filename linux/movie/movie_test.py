#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generated BIKb frames. Each plane uses a single constant colour."""
import os
from pathlib import Path
from struct import pack, unpack
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from preview_test import mix  # noqa: E402


def plane(count, value):
    # The first two bundles contain block types and colours. Type 5
    # fills an 8x8 block. Each of the eight unused bundles has length zero.
    if not 0 < count < 1 << 13:
        raise ValueError("expected one 13-bit bundle per plane")
    fields = [(count, 13), (int("5" * count, 16), count * 4),
              (count, 13), (int.from_bytes(bytes([value]) * count, "little"), count * 8)]
    code = bits = 0
    for symbol, width in fields:
        code |= symbol << bits
        bits += width
    return code.to_bytes(((bits + 8*13 + 31) // 32) * 4, "little")


def sample(audio=False, sync=False, *, width=16, height=16, levels=(20, 100, 220, 170, 80, 20)):
    # 4:2:0 video needs whole 8x8 blocks even on the half-size chroma planes.
    if width <= 0 or height <= 0 or width % 16 or height % 16:
        raise ValueError("expected positive multiples of 16")
    rate, divisor = 10, 1
    if sync:
        # Each frame is exactly as long as one 960-sample mono DCT packet.
        rate, divisor = 22050, 960
        levels = [20] * 8 + [220] * 8 + [20] * 8
    blocks = (width // 8) * (height // 8)
    chroma = plane(blocks // 4, 128) * 2
    frames = [plane(blocks, y) + chroma for y in levels]
    track = b""
    if audio:
        # One mono Bink DCT packet before each video frame.
        track = pack("<IHHI", 1920, 22050, 0x5000, 0)
        for i, frame in enumerate(frames):
            # BIKb uses two flag bits followed by a floating-point DC value.
            # Dark frames are positive and light frames are negative.
            value = (131072.0 if levels[i] == 20 else -131072.0) if sync else 0.0
            dc = unpack("<I", pack("<f", value))[0] << 2
            frames[i] = pack("<IIQ", 68, 1920, dc) + bytes(56) + frame
    length, count = len(frames[0]), len(frames)
    start = 44 + len(track) + 4 * count
    head = pack("<4s10I", b"BIKb", start + count * length - 8, count, length, count,
                width, height, rate, divisor, 0, int(audio))
    index = b"".join(pack("<I", start + i * length + 1) for i in range(count))
    return head + track + index + b"".join(frames)


def nested_movie(game, root, env, name, data, expected):
    # The two entries sort in signed MIX order. Even if their bytes would
    # form a valid stream, one movie must never read into the next member.
    outer = root / "Ra2md.mix"
    for limit in (len(data), 12):
        films = mix({name: data[:limit], "END5.BIN": data[limit:] + b"tail"})
        local = mix({"MOVMD02.MIX": films})
        outer.write_bytes(mix({"LOCALMD.MIX": local}))
        result = subprocess.run([game, "--movie", name.lower()], cwd=root, env=env,
                                capture_output=True, text=True, timeout=12)
        log = result.stdout + result.stderr
        if limit == len(data):
            assert result.returncode == 0 and expected in log, log
        else:
            assert result.returncode == 1 and expected not in log, log
            assert "Sanitizer" not in log and "runtime error:" not in log, log
    outer.unlink()


def external_files(game, root, env, suffix, content):
    # A short archive name may have the same spelling as a file chosen
    # elsewhere. The explicit path always selects that file, even on error.
    with tempfile.TemporaryDirectory(prefix="外部 影片 ") as tmp:
        folder = Path(tmp).joinpath(*(["中文 目录"] * 24))
        folder.mkdir(parents=True)
        # No GAME.FNT in this directory. The standalone player should use
        # the menu font and match a Unicode basename, without its suffix.
        caption = '<Time=00:00:00:00, Duration=00:00:00:10, Position=23:Center, Color=255:0:0, Text="中A">'
        other = '外部影片 十一月. ' + '台词' * 14
        (folder / "SubTitleMD.txt").write_text(
            f"\ufeffBeginMovie {other}\r\n{caption}\r\n{caption.replace('00:00:00:00', '00:00:00:10')}\r\nEndMovie\r\n",
            encoding="utf-16le")
        (folder / "SUBTITLE.Txt").write_text(
            f"BeginMovie INTRO\n{caption}\nEndMovie\nBeginMovie {other}\n{caption}\nEndMovie",
            encoding="utf-16le")
        for stem in ("InTrO", other):
            file = folder / (stem + suffix)
            assert len(os.fsencode(file)) > 260
            local = root / file.name
            if stem != "InTrO":
                local.write_bytes(b"bad local clip")
            cmd = [game, "--game-dir", root, "--movie", file]
            file.write_bytes(content)
            result = subprocess.run(cmd, cwd=tmp, env=env, capture_output=True, text=True, timeout=12)
            log = result.stdout + result.stderr
            assert result.returncode == 0 and "picture 800x400 at 0,100" in log, log
            count = 1 if stem == "InTrO" else 2
            assert f"ra2: {count} movie captions" in log, log
            assert file.read_bytes() == content
            if stem == "InTrO":
                file.write_bytes(b"bad external clip")
                for missing in (False, True):
                    if missing:
                        file.unlink()
                    result = subprocess.run(cmd, cwd=tmp, env=env, capture_output=True, text=True, timeout=12)
                    log = result.stdout + result.stderr
                    assert result.returncode == 1 and "Sanitizer" not in log and "runtime error:" not in log, log
            else:
                assert local.read_bytes() == b"bad local clip"


def runtime_decoder(game, root, env, decoder):
    # The game has changed into the directory containing a movie. A relative
    # program selector must not select anything in that directory.
    folder = root / "工具 目录"
    folder.mkdir()
    binary = folder / "本地 ffmpeg"
    binary.symlink_to(Path(decoder).resolve(strict=True))
    cmd = [game, "--movie", "gray.bik"]
    for path in (binary.relative_to(root), folder / "missing", binary):
        child = dict(env, RA2_FFMPEG=str(path))
        result = subprocess.run(cmd, cwd=root, env=child, capture_output=True, text=True, timeout=12)
        if path == binary:
            assert result.returncode == 0 and "ra2: BinkHandle" in result.stdout, result
        else:
            assert result.returncode == 1 and "FFmpeg" in result.stderr, result
        assert "Sanitizer" not in result.stderr and "runtime error:" not in result.stderr


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="ra2 movie ") as path:
        root = Path(path)
        data = sample()
        (root / "gray.bik").write_bytes(data)
        (root / "silent.bik").write_bytes(sample(audio=True))
        (root / "sync.bik").write_bytes(sample(audio=True, sync=True))
        (root / "wide.bik").write_bytes(sample(width=864, height=432, levels=(20, 220)))
        (root / "tall.bik").write_bytes(sample(width=432, height=864, levels=(20, 220)))
        (root / "archive.mix").write_bytes(mix({"GRAY.BIK": data}))
        (root / "Movmd03.mix").write_bytes(mix({"INTRO.BIK": data}))
        (root / "invalid.bik").write_bytes(data[:50])
        (root / "broken.bik").write_bytes(data[:44] + bytes(len(data) - 44))
        env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
                   SDL_AUDIO_DRIVER="dummy", RA2_CONFIG_READONLY="1")
        for cmd in ([sys.argv[1]], [sys.argv[2], "--movie", "GRAY.BIK"],
                    [sys.argv[2], "--movie", "silent.bik"],
                    [sys.argv[2], "--self-test", "--movie", "intro.bik"]):
            subprocess.run(cmd, check=True, cwd=root, env=env, timeout=12)
        nested_movie(sys.argv[2], root, env, "INNER.BIK", sample(audio=True), "BinkHandle 16x16, 6 frames")
        if len(sys.argv) > 3:
            runtime_decoder(sys.argv[2], root, env, sys.argv[3])
        external_files(sys.argv[2], root, env, ".BiK", (root / "wide.bik").read_bytes())
        for name, expected in (("wide.bik", "800x400 at 0,100"), ("tall.bik", "300x600 at 250,0")):
            result = subprocess.run([sys.argv[2], "--movie", name], cwd=root, env=env, check=True,
                                    stdout=subprocess.PIPE, text=True, timeout=12)
            assert "ra2: picture " + expected in result.stdout, result.stdout
