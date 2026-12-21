#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the panel in fresh engine processes on generated maps."""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from base_map_test import plateau  # noqa: E402
from scout_map_test import field  # noqa: E402


def check(exe, root):
    script = Path(__file__).resolve().with_name("mission_test.py")
    # The other two corners are flat land and well clear of the two yards.
    village = plateau() + b"""[Structures]
0=Neutral,CAHSE01,256,44,80,0,None,0,0,1,0,0,None,None,None,0,0
1=Neutral,CAOILD,256,80,44,0,None,0,0,1,0,0,None,None,None,0,0
"""
    cases = [(("--skirmish",), "Ridge.yrm", field(), "en"),
             (("--base-battle", "--engineers", "--tech-sites"), "Upland.map", village, "zh"),
             (("--base-battle", "--engine-sidebar", "--resolution", "1366x768"), "Hills.map", plateau(), "zh")]
    for mode, name, data, language in cases:
        path = root / name
        path.write_bytes(data)
        env = dict(os.environ, HOME=str(root), XDG_CONFIG_HOME=str(root / "config"),
                   SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy",
                   RA2_LANGUAGE=language, RA2_CONFIG_READONLY="1", RA2_TEST_MINIMAP="1")
        cmd = [sys.executable, script, "--interactive", exe, "--self-test", *mode, "--battlefield", name]
        p = subprocess.run(cmd, cwd=root, env=env, timeout=34, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        print(p.stdout[-1600:])
        if p.returncode or "ra2: minimap controls" not in p.stdout or "runtime error" in p.stdout or "Sanitizer" in p.stdout:
            raise AssertionError(f"{name} minimap failed ({p.returncode})")
        if "--tech-sites" in mode:
            assert "ra2: minimap neutral shelter and site, fog, radar and capture OK" in p.stdout, p.stdout[-1600:]
        assert path.read_bytes() == data


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 minimap ") as tmp:
        check(Path(sys.argv[1]).resolve(strict=True), Path(tmp))
