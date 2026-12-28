# SPDX-License-Identifier: GPL-3.0-or-later
"""Optional Gymnasium task. Scout for the first enemy on the real practice board."""
import gymnasium as gym
import numpy as np

from .ra2_env import Arena


class ScoutEnv(gym.Env):
    """Move one starting vehicle. No scripted assistance or world labels.

    Success is seeing an enemy in a *sampled player observation*. Contacts that
    appear and disappear between decisions do not count. The rest of the army
    remains under its default orders.
    """
    metadata = {"render_modes": []}
    directions = ((1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1), (0, -1), (1, -1))
    ticks = 40
    horizon = 12
    _encoding = bytes.maketrans(b".012", bytes(range(4)))

    def __init__(self, *, exe=None):
        self.action_space = gym.spaces.Discrete(len(self.directions))
        self.observation_space = gym.spaces.Dict({
            "position": gym.spaces.Box(0, 511, (2,), dtype=np.int32),
            "hp": gym.spaces.Discrete(121),
            "contacts": gym.spaces.Discrete(65536),
            "sight": gym.spaces.Box(0, 3, (72, 24), dtype=np.uint8),
            "frame": gym.spaces.Discrete(self.ticks * self.horizon + 1),
        })
        self.arena = Arena(exe=exe, max_frames=self.ticks * self.horizon, labels=False)
        self._done = True

    def _observe(self, obs):
        self._vehicle = next((u for u in obs["own"] if u["uid"] == self._uid), None)
        unit = self._vehicle or {"x": 0, "y": 0, "hp": 0}
        mask = obs["sight"].encode("ascii").translate(self._encoding)
        return dict(position=np.array([unit["x"], unit["y"]], dtype=np.int32),
                    hp=unit["hp"], contacts=len(obs["contacts"]), frame=obs["frame"],
                    sight=np.frombuffer(mask, dtype=np.uint8).reshape(72, 24).copy())

    def reset(self, *, seed=None, options=None):
        super().reset(seed=seed)
        if seed is None:
            seed = int(self.np_random.integers(2**31))
        if options:
            raise ValueError("This ground exercise has no reset options")
        obs, _ = self.arena.reset(seed=int(seed) % 2**31)
        geo = self.arena.geometry
        if (geo["height"], geo["width"]) != (72, 24):
            raise RuntimeError("Expected the 24 x 72 practice board")
        self._targets = {tuple(xy) for xy, ok in zip(geo["cells"], geo["playable"]) if ok == "1"}
        self._uid = next(u["uid"] for u in obs["own"] if u["kind"] == "vehicle")
        self._done = False
        state = self._observe(obs)
        self._explored = state["sight"] >= 2
        return state, {"seed": int(seed) % 2**31}

    def step(self, action):
        if self._done:
            raise gym.error.ResetNeeded("Call reset() before stepping")
        if not self.action_space.contains(action):
            raise ValueError("Choose one of eight directions")
        dx, dy = self.directions[int(action)]
        x, y = self._vehicle["x"], self._vehicle["y"]
        # Clip the destination to public map bounds. Do not query hidden obstacles.
        commands = []
        for n in range(6, 0, -1):
            dest = (x + n * dx, y + n * dy)
            if dest in self._targets:
                commands.append(("move", self._uid, *dest))
                break
        obs, _, ended, limit, info = self.arena.step(commands, ticks=self.ticks)
        state = self._observe(obs)
        queued = bool(commands and info["orders"][0]["queued"])
        visible_or_known = state["sight"] >= 2
        explored = int(np.count_nonzero(visible_or_known & ~self._explored))
        self._explored |= visible_or_known
        success = bool(obs["contacts"])
        lost = self._vehicle is None or ended
        # A small intermediate incentive uses only newly explored map cells.
        reward = explored / 1000 - 0.02 - (0 if queued else 0.05)
        if success:
            reward += 1.0
        elif lost:
            reward -= 1.0
        terminated = success or lost
        truncated = limit and not terminated
        self._done = terminated or truncated
        return state, reward, terminated, truncated, {
            "success": success, "explored": explored, "queued": queued, "result": info["result"],
        }

    def close(self):
        self._done = True
        self.arena.close()
