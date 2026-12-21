#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Measure movie sound on the command-line player without opening a speaker."""
from array import array
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from movie_test import sample  # noqa: E402
from vqa_test import clip  # noqa: E402


def check_pcm(pcm, frames):
    # The generated VQA alternates two constant sample levels at 15 fps.
    # Allow for resampling at each transition and SDL's final silent buffers.
    data = pcm[::2]
    step = 48000 // 15
    start = next((i for i, value in enumerate(data) if abs(value) > 4000), None)
    assert start is not None and max(map(abs, data)) < 14000, (frames, start)
    for i in range(frames):
        middle = start + i * step + step // 2
        window = data[middle - 200:middle + 200]
        sign = 1 if i % 2 else -1
        assert len(window) == 400 and min(window) * sign > 5000 and max(window) * sign > 5000, (
            frames, i, len(data), sum(window))
    assert max(map(abs, data[start + frames * step + 200:]), default=0) < 500, frames


def check(game, root, name, data, frames=None, levels=("0.0", "0.5", "1.0")):
    source = root / name
    source.write_bytes(data)
    raw = root / "playback.raw"
    env = dict(os.environ, HOME=str(root), XDG_CONFIG_HOME=str(root / "config"),
               SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="disk",
               SDL_AUDIO_FORMAT="S16LE", SDL_AUDIO_FREQUENCY="48000", SDL_AUDIO_CHANNELS="2",
               SDL_AUDIO_DISK_OUTPUT_FILE=str(raw), RA2_CONFIG_READONLY="1")
    peaks = []
    for level in levels:
        (root / "Ra2Md.ini").write_text(f"[Audio]\nVoiceVolume={level}\n", encoding="ascii")
        raw.unlink(missing_ok=True)
        result = subprocess.run([game, "--movie", name], cwd=root, env=env, timeout=12,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if result.returncode or "Sanitizer" in result.stdout or "runtime error:" in result.stdout:
            raise AssertionError(f"{name}: {level}, exit {result.returncode}\n{result.stdout[-1200:]}")
        pcm = array("h", raw.read_bytes())
        assert len(pcm) > 4000, (name, level, len(pcm))
        if frames and level == "1.0":
            check_pcm(pcm, frames)
        peaks.append(max(map(abs, pcm)))
    # The two formats have different gain curves. Both must silence the
    # entire clip on mute and reduce the signal at the middle setting.
    if len(levels) == 3:
        assert peaks[0] == 0 and 0 < peaks[1] < peaks[2], (name, peaks)
    print(f"ra2: {name}, peaks {peaks}")


if __name__ == "__main__":
    probe, game = (Path(value).resolve(strict=True) for value in sys.argv[1:3])
    status = subprocess.run([probe, "--check-disk-driver"], timeout=5).returncode
    if status == 77:
        print("SDL disk audio driver unavailable")
        sys.exit(status)
    assert status == 0, status
    with TemporaryDirectory(prefix="ra2 volume ") as folder:
        check(game, Path(folder), "voice.vqa", clip(count=12, audio="pcm"), frames=12)
        for n in (1, 5, 30):
            check(game, Path(folder), f"tail{n}.vqa", clip(count=n, audio="pcm"),
                  frames=n, levels=("1.0",))
        if sys.argv[3] == "1":
            check(game, Path(folder), "voice.bik", sample(audio=True, sync=True))
