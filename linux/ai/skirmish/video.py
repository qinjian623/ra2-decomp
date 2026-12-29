# SPDX-License-Identifier: GPL-3.0-or-later
"""Encode the player's actual display in an optional silent MP4."""
from contextlib import contextmanager
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory


@contextmanager
def recording(destination):
    if destination is None:
        yield None
        return
    path = Path(destination).absolute()
    if path.suffix.lower() != ".mp4":
        raise ValueError("Use an .mp4 filename")
    if path.exists() or path.is_symlink():
        raise FileExistsError(f"{path} already exists")
    # Only publish a file after both the game and the encoder have succeeded.
    with TemporaryDirectory(dir=path.parent) as scratch:
        temp = Path(scratch) / "capture.mp4"
        command = [
            "ffmpeg", "-nostdin", "-v", "error", "-n", "-f", "rawvideo", "-pixel_format", "rgb565le",
            "-video_size", "800x600", "-framerate", "30", "-i", "pipe:0", "-an",
            "-vf", "scale=out_color_matrix=bt709:in_range=full:out_range=tv,format=yuv420p",
            "-c:v", "libx264", "-preset", "veryfast", "-threads", "4", "-crf", "17", "-g", "60",
            "-fps_mode", "passthrough", "-color_primaries", "bt709", "-color_trc", "bt709",
            "-colorspace", "bt709", "-movflags", "+faststart", temp,
        ]
        with subprocess.Popen(command, stdin=subprocess.PIPE) as encoder:
            try:
                yield encoder.stdin.fileno()
            finally:
                encoder.stdin.close()
                try:
                    encoder.wait(timeout=60)
                except subprocess.TimeoutExpired:
                    encoder.kill()
                    raise TimeoutError("Encoder did not finish") from None
            if encoder.returncode:
                raise RuntimeError(f"Video encoder exited with {encoder.returncode}")
        os.link(temp, path)
