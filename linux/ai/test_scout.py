# SPDX-License-Identifier: GPL-3.0-or-later
"""Optional Gymnasium checks, run separately from the stdlib bot tests."""
import json
from pathlib import Path
from random import Random
import sys
from tempfile import TemporaryDirectory
import unittest

from gymnasium.utils.env_checker import check_env
import numpy as np

from .scout import ScoutEnv
from .train_scout import episode, run


EXE = None


class ScoutTests(unittest.TestCase):
    def test_gym(self):
        with ScoutEnv(exe=EXE) as env:
            check_env(env, skip_render_check=True)
            initial, _ = env.reset(seed=12345)
            with self.assertRaises(PermissionError):
                env.arena.world()
            seen = initial["sight"] >= 2
            self.assertEqual(initial["contacts"], 0)
            self.assertEqual(initial["sight"].shape, (72, 24))
            for direction in [1] * env.horizon:
                obs, reward, ended, limit, info = env.step(direction)
                self.assertTrue(env.observation_space.contains(obs))
                known = obs["sight"] >= 2
                self.assertEqual(info["explored"], np.count_nonzero(known & ~seen))
                seen |= known
                if ended or limit:
                    break
            self.assertTrue(ended and info["success"] and reward > 0 and not limit)
            self.assertGreater(obs["contacts"], 0)

    def test_train_and_reload(self):
        with TemporaryDirectory() as d, ScoutEnv(exe=EXE) as env:
            directory = Path(d)
            run(env, directory, 3, 2, 9876)
            def log(name):
                return [json.loads(r) for r in (directory / name).read_text().splitlines()]
            train, held = log("train.jsonl"), log("eval.jsonl")
            self.assertEqual((len(train), len(held)), (3, 6))
            keys = [{r["seed"] for r in held if r["policy"] == label}
                    for label in ("random", "diagonal", "learned")]
            self.assertTrue(keys[0] == keys[1] == keys[2])
            self.assertFalse(keys[0] & {r["seed"] for r in train})
            model = json.loads((directory / "model.json").read_text())
            self.assertTrue(model["q"])
            for row in held:
                if row["policy"] == "learned":
                    self.assertEqual(row, episode(env, row["seed"], "learned", model["q"], Random(0)))


if __name__ == "__main__":
    if len(sys.argv) > 1 and not sys.argv[1].startswith("-"):
        EXE = Path(sys.argv.pop(1))
    unittest.main()
