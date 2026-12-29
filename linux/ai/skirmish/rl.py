# SPDX-License-Identifier: GPL-3.0-or-later
"""Gymnasium and two-seat reinforcement learning on installed Battle maps.

Install ra2skirmish[rl]. Neither the engine nor original data is in the wheel.
No policy, trainer, network game, or global observation is started on import.
"""
from contextlib import ExitStack
from copy import deepcopy
from functools import lru_cache
import math
import sys

import gymnasium as gym
import numpy as np

from .features import BattleFeatures
from .game import ENGINE, Battle, BattlePair, number
from .journal import Recorder


@lru_cache(maxsize=1)
def _rgb565():
    # Expand 5/6-bit components once, including both 0 and 255.
    words = np.arange(65536, dtype=np.uint16)
    red, green, blue = words >> 11, (words >> 5) & 63, words & 31
    return np.stack(((red << 3) | (red >> 2), (green << 2) | (green >> 4),
                     (blue << 3) | (blue >> 2)), axis=1).astype(np.uint8)


def _rgb(pixels):
    if pixels is None:
        return np.zeros((600, 800, 3), dtype=np.uint8)
    return _rgb565()[np.frombuffer(pixels, dtype="<u2").reshape(600, 800)]


def _index(value, size):
    if isinstance(value, np.ndarray) and value.shape == ():
        value = value.item()
    if isinstance(value, np.integer):
        value = int(value)
    return number(value, 0, size - 1, "action")


class _Episodes:
    """Share native lifecycle and episode semantics without sharing player state."""

    paired = False
    metadata = {"render_modes": ["rgb_array"]}

    def __init__(self, game_dir, *, engine=ENGINE, map_name=None, player="Russians", enemy="Americans",
                 swap=False, fog=True, labels=False, ticks=12, max_frames=24000, features=None,
                 reward_bonus=None, record=None, record_world=False, record_screen=False, render_mode=None):
        self.ticks = number(ticks, 1, 4096, "ticks")
        self.max_frames = number(max_frames, 1, 2**31 - 1, "max_frames")
        if render_mode not in (None, "rgb_array"):
            raise ValueError("Expected render_mode=None or 'rgb_array'")
        self.render_mode = render_mode
        self.metadata = {**self.metadata, "render_fps": max(1, round(30 / self.ticks))}
        self._game_dir = game_dir
        self._options = dict(engine=engine, map_name=map_name, player=player, enemy=enemy,
                             swap=swap, fog=fog, labels=labels, screens=record_screen or render_mode is not None)
        self._encoders = tuple(BattleFeatures(**(features or {})) for _ in range(2 if self.paired else 1))
        self.observation_space = self._encoders[0].observation_space
        self.action_space = self._encoders[0].action_space
        if reward_bonus is not None and not callable(reward_bonus):
            raise TypeError("reward_bonus must be callable")
        self._bonus = reward_bonus
        self._log = Recorder(record, labels=labels, record_world=record_world, record_screen=record_screen)
        self._stack = None
        self._active = False

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self._shutdown(exc)

    def _reset(self, seed, options):
        if options:
            raise ValueError("Choose map, participants and fog when creating the environment")
        if seed is None:
            seed = int(self.np_random.integers(0, 2**31))
        number(seed, 0, 2**31 - 1, "seed")
        self._active = False
        try:
            if self._stack is None:
                with ExitStack() as stack:
                    if self._log:
                        stack.enter_context(self._log)
                    if self.paired:
                        worker = BattlePair(self._game_dir, seed=seed, **self._options)
                    else:
                        worker = Battle(self._game_dir, seed=seed, reusable=True, survey_ticks=0, **self._options)
                    self._worker = stack.enter_context(worker)
                    self._games = worker._games if self.paired else (worker,)
                    self._stack = stack.pop_all()
            else:
                self._worker.reset(seed=seed)
            catalog = self._worker.arsenal
            for encoder, game in zip(self._encoders, self._games):
                encoder.reset(game.match, catalog)
            obs = self._observe(False)
            # SyncVectorEnv may hand nested lists straight to the caller.
            infos = tuple(dict(match=deepcopy(game.match), frame=0, seed=seed) for game in self._games)
            self._active = True
            if self._log:
                self._log.start(self._games, rl=True)
            return obs, infos
        except BaseException:
            self._shutdown(sys.exc_info())
            raise

    def _observe(self, terminated):
        if terminated:
            # Never expose observer mode, even to a player whose seat won.
            return tuple(f.empty() for f in self._encoders)
        views = []
        for encoder, game in zip(self._encoders, self._games):
            game.survey()
            views.append(encoder.encode(game.state, validate=game.validate))
        return tuple(views)

    def world(self, *, terrain=False, seat=0):
        """Read opt-in critic labels. These are absent from policy observations and info."""
        if not self._options["labels"]:
            raise PermissionError("Set labels=True to read training labels")
        if self._stack is None:
            raise RuntimeError("Call reset() before world()")
        game = self._games[number(seat, 0, len(self._games) - 1, "seat")]
        try:
            return game.world(terrain=terrain)
        except BaseException:
            self._shutdown(sys.exc_info())
            raise

    def render(self, *, seat=0):
        """Return a private RGB array. Before tick 1 and after elimination return black."""
        if self.render_mode is None:
            return None
        if self._stack is None:
            raise gym.error.ResetNeeded("Call reset() before render()")
        game = self._games[number(seat, 0, len(self._games) - 1, "seat")]
        try:
            return _rgb(game.screen())
        except BaseException:
            self._shutdown(sys.exc_info())
            raise

    def _step(self, actions):
        if not self._active:
            raise gym.error.ResetNeeded("Call reset() before stepping a new episode")
        indices = [_index(a, f.max_actions) for f, a in zip(self._encoders, actions, strict=True)]
        invalid = [f.candidates[i] is None for f, i in zip(self._encoders, indices)]
        # Gym's ordinary Discrete.sample() may select a masked slot. Do not
        # reinterpret that slot as some other unit's order.
        commands = [f.decode(0 if bad else i) for f, i, bad in zip(self._encoders, indices, invalid)]
        old = tuple(g.state for g in self._games)
        frame = old[0]["frame"]
        requested = min(self.ticks, self.max_frames - frame)
        self._active = False
        try:
            self._worker.step(*commands, ticks=requested)
            states = tuple(g.state for g in self._games)
            if any(s["result"] == "aborted" for s in states):
                raise RuntimeError("Native battle aborted")
            terminated = states[0]["result"] != "running"
            advanced = states[0]["frame"] - frame
            truncated = not terminated and states[0]["frame"] >= self.max_frames
            obs = self._observe(terminated)
            rewards = [float((s["result"] == "victory") - (s["result"] == "defeat")) for s in states]
            if self._bonus is not None:
                bonuses = [float(self._bonus(prev, tuple(cmds), cur, terminated, truncated))
                           for prev, cmds, cur in zip(old, commands, states)]
                if self.paired:
                    delta = bonuses[0] - bonuses[1]
                    bonuses = [delta, -delta]
                rewards = [r + b for r, b in zip(rewards, bonuses)]
                if not all(map(math.isfinite, rewards)):
                    raise ValueError("Non-finite reward")
            infos = tuple(dict(result=s["result"], frame=s["frame"], requested=requested,
                               advanced=advanced, invalid_action=bad, orders=tuple(s["orders"]),
                               actions=tuple(cmds), **({"report": s["report"]} if terminated else {}))
                          for s, bad, cmds in zip(states, invalid, commands))
            if self._log:
                self._log.write(self._games, commands, requested, advanced, indices=indices, rewards=rewards,
                                invalid=invalid, truncated=truncated)
            self._active = not (terminated or truncated)
            return obs, tuple(rewards), terminated, truncated, infos
        except BaseException:
            self._shutdown(sys.exc_info())
            raise

    def close(self):
        self._shutdown((None, None, None))

    def _shutdown(self, exc):
        self._active = False
        if self._stack is not None:
            stack, self._stack = self._stack, None
            self._games = ()
            self._worker = None
            # Let the native process distinguish normal shutdown from an
            # existing failure, so its exit status cannot hide that failure.
            stack.__exit__(*exc)


class BattleEnv(_Episodes, gym.Env):
    """Single-agent Gymnasium environment against the installed highest difficulty AI."""

    @property
    def features(self):
        return self._encoders[0]

    def reset(self, *, seed=None, options=None):
        gym.Env.reset(self, seed=seed)
        observations, infos = self._reset(seed, options)
        return observations[0], infos[0]

    def step(self, action):
        obs, rewards, terminated, truncated, infos = self._step((action,))
        return obs[0], rewards[0], terminated, truncated, infos[0]

    def action_masks(self):
        return self.features.action_masks()


class BattleDuel(_Episodes):
    """Joint two-player API. Spaces describe one seat. A joint step is one transition."""

    paired = True

    @property
    def features(self):
        return self._encoders

    def reset(self, *, seed=None, options=None):
        if seed is not None or not hasattr(self, "np_random"):
            self.np_random, _ = gym.utils.seeding.np_random(seed)
        return self._reset(seed, options)

    def step(self, red, blue):
        return self._step((red, blue))

    def action_masks(self):
        return tuple(f.action_masks() for f in self._encoders)
