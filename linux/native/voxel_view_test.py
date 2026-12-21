#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "map" / "voxel"))
from model_test import fixtures, hva, vxl, RGB  # noqa: E402

with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    fixtures(root)
    (root / "Models.mix").rename(root / "Expandmd99.mix")
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy",
               SDL_RENDER_DRIVER="software", RA2_CONFIG_READONLY="1")
    def view(file, frames, game=root):
        proc = subprocess.run([sys.argv[1], "--game-dir", game, "--self-test", "--voxel", file],
                              env=env, capture_output=True, text=True, timeout=8)
        if proc.returncode != int(not frames) or "Sanitizer" in proc.stderr or "runtime error" in proc.stderr:
            raise AssertionError(f"{file}: {proc.returncode}\n{proc.stdout}{proc.stderr}")
        if frames:
            assert f"{frames} animation frames" in proc.stdout
        else:
            assert "cannot load" in proc.stderr

    for file, frames in [("box.vxl", 2), ("sparse.vxl", 1), ("double.vxl", 2),
                         ("short.vxl", 0), ("notfound.vxl", 0)]:
        view(file, frames)

    # The installed box has two frames. The selected model is static until
    # an animation appears next to it. It can also supply its own palette.
    with tempfile.TemporaryDirectory(prefix="外部 模型 ") as folder:
        deep = Path(folder).joinpath(*(["模型 目录"] * 24))
        deep.mkdir(parents=True)
        box = deep / "BoX.vXL"
        box.write_bytes(vxl(1))
        assert len(os.fsencode(box)) > 260
        view(box, 1)
        motion = deep / "boX.HvA"
        motion.write_bytes(hva(2))
        view(box, 0)
        motion.write_bytes(hva(1))
        view(box, 2)
        empty = root / "empty"
        empty.mkdir()
        name = box.rename(deep / "测试 飞机.vxl")
        motion.rename(name.with_suffix(".hva"))
        view(name, 2, empty)
        unit = deep / "UnItTem.PAL"
        unit.write_bytes(RGB)
        view(name, 2, empty)
        # A damaged companion is distinct from an absent one.
        (deep / "VoXels.Vpl").write_bytes(b"incomplete")
        view(name, 0)
        assert name.read_bytes() == vxl(1) and unit.read_bytes() == RGB
