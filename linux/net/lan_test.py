#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run two independent LAN clients using loopback addresses only."""
import os
from pathlib import Path
import select
import subprocess
import sys
import tempfile


def exchange(exe, mode, directory, *args):
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy",
               SDL_RENDER_DRIVER="software", RA2_CONFIG_READONLY="1",
               RA2_IPX_LOCAL="", RA2_IPX_PEERS="")
    port = str(40000 + os.getpid() % 20000)
    host = subprocess.Popen([exe, "host", port, mode, *args], stdout=subprocess.PIPE, env=env, cwd=directory)
    try:
        if not select.select([host.stdout], [], [], 5)[0] or host.stdout.readline() != b"ready\n":
            raise RuntimeError("Game host did not initialize")
        subprocess.run([exe, "guest", port, mode, *args], env=env, cwd=directory, check=True, timeout=12)
        if host.wait(timeout=10):
            raise RuntimeError("Game host failed")
    finally:
        if host.poll() is None:
            host.kill()
            host.wait()
        host.stdout.close()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="ra2 lan ") as folder:
        duel = sys.argv[2:] == ["duel"]
        modes = ("automatic", "direct")
        if duel:
            modes += ("leave", "mismatch", "disconnect", "final-mismatch", "final-disconnect")
        for mode in modes:
            exchange(Path(sys.argv[1]).resolve(strict=True), mode, folder)
            if duel and mode in ("automatic", "direct"):
                host = (Path(folder) / "host.trace").read_bytes()
                guest = (Path(folder) / "guest.trace").read_bytes()
                if not host or host != guest:
                    raise RuntimeError(f"{mode}: peers disagree on frame-by-frame unit or projectile states")
