#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run a whole LAN battle with two native windows and SDL input."""
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory


sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "net"))
from duel_map_test import install  # noqa: E402


def play(exe, root, driver="dummy", scenario=None):
    if scenario:
        install(root / "host", True, "map")
        install(root / "guest", False, scenario)
    initial_files = sorted(root.rglob("*"))
    rejected = scenario == "map-height"
    base = dict(os.environ, SDL_RENDER_DRIVER="software", SDL_VIDEO_DRIVER=driver,
                SDL_AUDIO_DRIVER="dummy", RA2_CONFIG_READONLY="1")
    port = str(22000 + os.getpid() % 8000)
    clients = []
    results = []
    try:
        for mode, local, other in (("--host", "127.82.64.1", "127.82.64.2"),
                                   ("--join", "127.82.64.2", "127.82.64.1")):
            env = dict(base, RA2_IPX_LOCAL=local, RA2_IPX_PEERS=other)
            room = " 红队𠀀 蓝队a" if not scenario else "Match 1"
            args = [exe, "--self-test", mode, room, "--port", port]
            cwd = root
            if scenario:
                cwd /= "host" if mode == "--host" else "guest"
                args += ["--battlefield", "host.map" if mode == "--host" else "guest.mpr"]
            clients.append(subprocess.Popen(args,
                                             cwd=cwd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                             text=True))
        for client in clients:
            log, _ = client.communicate(timeout=24)
            print(log, end="")
            if rejected:
                assert client.returncode == 1 and "LAN MAP MISMATCH frame 0" in log, log
                assert "Sanitizer" not in log and "runtime error" not in log, log
                continue
            end = re.search(r"LAN finished frame (\d+), HP (\d+)/(\d+)", log)
            if end and not client.returncode and "Sanitizer" not in log and "runtime error" not in log:
                results.append(tuple(map(int, end.groups())))
        assert sorted(root.rglob("*")) == initial_files
        if rejected:
            return
        assert len(results) == 2 and results[0] == results[1], results
        frame, vehicle, infantry = results[0]
        assert frame > 0 and (not vehicle or not infantry) and vehicle < 220 and infantry < 120
    finally:
        for client in clients:
            if client.poll() is None:
                client.kill()
            client.wait()


if __name__ == "__main__":
    for case in (None, "map", "map-height"):
        with TemporaryDirectory(prefix="ra2 duel test ") as directory:
            play(Path(sys.argv[1]).resolve(strict=True), Path(directory), *sys.argv[2:], scenario=case)
