# SPDX-License-Identifier: GPL-3.0-or-later
"""Battle RL tests with only the native process replaced. No game data required."""
from base64 import b64decode
from functools import partial
from importlib.util import find_spec
from io import BytesIO
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from linux.ai.skirmish import game  # noqa: E402

RL = find_spec("gymnasium") and find_spec("numpy")
if RL:
    import gymnasium as gym
    from gymnasium.utils.env_checker import check_env
    import numpy as np

    from linux.ai.skirmish.rl import BattleDuel, BattleEnv


SMALL = dict(max_own=4, max_contacts=3, max_actions=8, map_size=8)


class Endpoint:
    """In-memory pipe for one seat, with injectable failure on the next read."""

    def __init__(self, test, engine, directory, args, capture_fd):
        self.test, self.args = test, list(args)
        self.proc = SimpleNamespace(stdin=self)
        self.command = "initial"
        self.closed = False
        self.screens = self.pending_pixels = False
        self.frame = self.extra = 0
        self.result = "running"
        self.inject = None
        test.links.append(self)

    def __enter__(self):
        self.paired = "--peer" in self.args
        self.seat = int(self.args[self.args.index("--peer") + 1]) if self.paired else 0
        self.test.events.append(("open", self.seat))
        return self

    def __exit__(self, *_):
        self.test.assertFalse(self.closed)
        self.closed = True

    def write(self, message):
        self.test.assertIsNone(self.command)
        self.test.assertFalse(self.pending_pixels)
        self.test.assertFalse(self.closed)
        self.command = message.decode("ascii").removesuffix("\n")
        self.test.events.append(("send", self.seat, self.command))
        return len(message)

    def receive(self):
        command, self.command = self.command, None
        self.test.events.append(("read", self.seat, command))
        if self.inject is not None:
            if isinstance(self.inject, BaseException):
                raise self.inject
            return self.inject
        cmd, *orders = command.split("\t")
        if cmd == "arsenal":
            return {"MCV": dict(kind="mcv", hp=750, weapons=[]), "POWER": dict(kind="building", weapons=[])}
        if cmd == "survey":
            return dict(terrain=dict(sight=[[16, 10, 22, 2]], runs=[[16, 10, 22, "land"]], ore=[]), sites={})
        if cmd == "validate":
            return dict(orders=["disabled" if o.startswith("stop ") else None for o in orders])
        if cmd == "screen":
            self.test.assertTrue(self.screens)
            self.test.assertGreater(self.frame, 0)
            self.test.assertEqual(self.result, "running")
            self.pending_pixels = True
            return {"rgb565le": 960000}
        if cmd in ("world", "world terrain"):
            self.test.assertIn("--labels", self.args)
            return dict(frame=self.frame, seat=self.seat, objects=[{"id": -99, "hidden": True}],
                        terrain=cmd == "world terrain")
        if cmd == "initial":
            players = ["Russians", "Americans"]
            spawns = [[16, 16], [18, 16]]
            seed = int(self.args[self.args.index("--seed") + 1])
            match = dict(map="Test.MAP", size=[20, 24], seed=seed, difficulty=0, ai_triggers=12,
                         self_play=self.paired, seat=self.seat, fog="--fog" in self.args,
                         player=players[self.seat], enemy=players[1-self.seat],
                         spawn=spawns[self.seat], other_spawn=spawns[1-self.seat])
            return dict(match=match, **self.state())
        if cmd.startswith("reset "):
            self.test.assertIn("--reuse", self.args)
            self.frame = self.extra = 0
            self.result = "running"
            return dict(seed=int(cmd.split()[1]), **self.state())
        self.test.assertTrue(cmd.startswith("step "))
        self.frame += int(cmd.split()[1]) + self.extra
        return self.state(orders)

    def read_screen(self):
        self.test.assertTrue(self.pending_pixels)
        self.pending_pixels = False
        # Four large quadrants make orientation, RGB565 byte order and seat
        # mixups visible even after lossy JPEG compression.
        red, blue = b"\x00\xf8", b"\x1f\x00"
        if self.seat:
            red, blue = blue, red
        top = red * 400 + b"\xe0\x07" * 400
        bottom = blue * 400 + b"\x10\x84" * 400
        return top * 300 + bottom * 300

    def state(self, orders=()):
        receipts = ["disabled" if o.startswith("stop ") else None for o in orders]
        reply = dict(frame=self.frame, result=self.result, orders=receipts)
        if self.result != "running":
            reply["report"] = {"elimination_frame": self.frame - self.extra}
            return reply
        unit = dict(id=10+self.seat, name="MCV", controllable=True, can_move=False,
                    can_deploy=not self.seat, x=16+self.seat*2, y=16, hp=750)
        return dict(**reply, obs=dict(own=[unit], contacts=[], money=1000+self.seat*500),
                    production=dict(available=["POWER"], busy={}, ready=None))


class EndpointTests(unittest.TestCase):
    def setUp(self):
        self.events, self.links = [], []
        replacement = patch.object(game, "_Process", partial(Endpoint, self))
        replacement.start()
        self.addCleanup(replacement.stop)

    def tearDown(self):
        self.assertTrue(all(link.closed for link in self.links))

    @staticmethod
    def colors(seat):
        red, blue = (255, 0, 0), (0, 0, 255)
        return [(200, 150, blue if seat else red), (600, 150, (0, 255, 0)),
                (200, 450, red if seat else blue), (600, 450, (132, 130, 132))]

    def check_jpeg(self, player, seat):
        from PIL import Image

        data = b64decode(player["screen_jpeg"], validate=True)
        with Image.open(BytesIO(data)) as image:
            self.assertEqual((image.format, image.mode, image.size), ("JPEG", "RGB", (800, 600)))
            for x, y, expected in self.colors(seat):
                actual = image.getpixel((x, y))
                for got, wanted in zip(actual, expected, strict=True):
                    self.assertAlmostEqual(got, wanted, delta=3)


class RecordingTests(EndpointTests):
    def test_raw_record_keeps_one_shot_commands_and_episode_boundaries(self):
        def commands(uid):
            # The iterator may reuse a list while producing multiple clicks.
            row = ["move", uid, 16, 17]
            yield row
            row[2] = 15
            yield row
            yield ("stop", uid)

        for count, factory in ((1, game.Battle), (2, game.BattlePair)):
            with self.subTest(seats=count), TemporaryDirectory() as directory:
                path = Path(directory) / "raw.jsonl"
                self.events.clear()
                with factory(".", seed=23, record=path, labels=True, record_world=True) as worker:
                    links = self.links[-count:]
                    worker.step(*(commands(10+i) for i in range(count)), ticks=4)
                    self.assertEqual(len(path.read_text(encoding="utf-8").splitlines()), 2)
                    for i, link in enumerate(links):
                        link.result = "defeat" if i else "victory"
                        link.extra = 78
                    worker.step(ticks=12)
                    with self.assertRaises(RuntimeError):
                        worker.step()
                    worker.reset(seed=42)
                    for i, link in enumerate(links):
                        link.result = "victory" if i else "defeat"
                    worker.step(ticks=3)
                rows = [json.loads(line) for line in path.read_text(encoding="utf-8").splitlines()]
                self.assertEqual([(r["episode"], r["frame"]) for r in rows],
                                 [(1, 0), (1, 4), (1, 94), (2, 0), (2, 3)])
                self.assertEqual([r["terminated"] for r in rows], [False, False, True, False, True])
                self.assertEqual((rows[2]["requested"], rows[2]["advanced"]), (12, 90))
                for r in rows:
                    self.assertEqual(len(r["players"]), count)
                    self.assertEqual(r["world"]["frame"], r["frame"])
                    for p in r["players"]:
                        self.assertEqual(p["match"]["seed"], 23 if r["episode"] == 1 else 42)
                        self.assertIsNone(p["action"])
                        self.assertIsNone(p["reward"])
                        self.assertNotIn("screen_jpeg", p)
                        self.assertEqual("survey" in p["state"], not r["terminated"])
                        self.assertEqual("report" in p["state"], r["terminated"])
                for seat, player in enumerate(rows[1]["players"]):
                    uid = 10 + seat
                    expected = [["move", uid, 16, 17], ["move", uid, 15, 17], ["stop", uid]]
                    self.assertEqual(player["actions"], expected)
                    self.assertEqual(player["state"]["orders"], [None, None, "disabled"])
                    self.assertIn(("send", seat, f"step 4\tmove {uid} 16 17\tmove {uid} 15 17\tstop {uid}"),
                                  self.events)

    def test_oversized_iterator_neither_advances_nor_records_either_seat(self):
        def too_many():
            for _ in range(65):
                yield ("deploy", 10)
            self.fail("Should stop reading the iterator after the 65th order")

        for factory in (game.Battle, game.BattlePair):
            with self.subTest(factory=factory), TemporaryDirectory() as directory:
                path = Path(directory) / "steps.jsonl"
                with factory(".", record=path) as worker:
                    first = ([("deploy", 10)],) if factory is game.BattlePair else ()
                    n = len(self.events)
                    with self.assertRaises(ValueError):
                        worker.step(*first, too_many())
                    self.assertEqual(n, len(self.events))
                    worker.step(*first, (("produce", "POWER") for _ in range(64)))
                initial, step = map(json.loads, path.read_text(encoding="utf-8").splitlines())
                self.assertIsNone(initial["world"])
                self.assertEqual(len(step["players"][-1]["actions"]), 64)
                self.assertEqual(len(step["players"][-1]["state"]["orders"]), 64)

    def test_raw_screens_require_opt_in_and_do_not_share_the_video_pipe(self):
        for factory in (game.Battle, game.BattlePair):
            with self.subTest(factory=factory), factory(".") as worker:
                worker.step()
                with self.assertRaises(RuntimeError):
                    worker.screen()
            with self.assertRaises(ValueError):
                factory(".", record_screen=True)
        with self.assertRaises(ValueError):
            game.Battle(".", capture_fd=9, screens=True)

    @unittest.skipUnless(find_spec("PIL"), "Recording JPEGs requires Pillow")
    def test_raw_screens_are_per_seat_and_absent_before_play_and_after_end(self):
        for count, factory in ((1, game.Battle), (2, game.BattlePair)):
            with self.subTest(seats=count), TemporaryDirectory() as directory:
                path = Path(directory) / "screens.jsonl"
                with factory(".", record=path, record_screen=True) as worker:
                    self.assertIsNone(worker.screen())
                    worker.step()
                    for i, link in enumerate(self.links[-count:]):
                        link.result = "defeat" if i else "victory"
                    worker.step()
                    self.assertIsNone(worker.screen())
                initial, active, end = map(json.loads, path.read_text(encoding="utf-8").splitlines())
                for seat in range(count):
                    self.assertIsNone(initial["players"][seat]["screen_jpeg"])
                    self.check_jpeg(active["players"][seat], seat)
                    self.assertIsNone(end["players"][seat]["screen_jpeg"])


@unittest.skipUnless(RL, "Install the optional Gymnasium SDK")
class BattleEnvTests(EndpointTests):
    def test_rgb_render_uses_each_seats_display_and_keeps_time_limit_pixels(self):
        for count, factory in ((1, BattleEnv), (2, BattleDuel)):
            with (self.subTest(seats=count),
                  factory(".", features=SMALL, render_mode="rgb_array", max_frames=17) as env):
                wait = (0,) * count
                with self.assertRaises(gym.error.ResetNeeded):
                    env.render()
                env.reset(seed=80)
                with self.assertRaises(ValueError):
                    env.render(seat=count)
                self.assertFalse(env.render().any())
                env.step(*wait)
                for seat in range(count):
                    pixels = env.render(seat=seat)
                    self.assertEqual((pixels.shape, pixels.dtype), ((600, 800, 3), np.uint8))
                    for x, y, rgb in self.colors(seat):
                        np.testing.assert_array_equal(pixels[y, x], rgb)
                pixels.fill(0)
                _, _, end, limit, _ = env.step(*wait)
                self.assertTrue(limit and not end)
                self.assertTrue(env.render().any())
                env.reset(seed=81)
                self.assertFalse(env.render().any())
                for i, link in enumerate(self.links[-count:]):
                    link.result = "defeat" if i else "victory"
                _, _, end, limit, _ = env.step(*wait)
                self.assertTrue(end and not limit)
                for seat in range(count):
                    self.assertFalse(env.render(seat=seat).any())

    @unittest.skipUnless(find_spec("PIL"), "Recording JPEGs requires Pillow")
    def test_rl_screen_recording_with_and_without_render_does_not_change_observations(self):
        for count, factory in ((1, BattleEnv), (2, BattleDuel)):
            with self.subTest(seats=count), TemporaryDirectory() as directory:
                path = Path(directory) / "frames.jsonl"
                mode = None if count == 1 else "rgb_array"
                with factory(".", features=SMALL, record=path, record_screen=True, render_mode=mode) as env:
                    env.reset(seed=0)
                    action = (0,) * count
                    obs, _, _, _, info = env.step(*action)
                    if mode is None:
                        self.assertIsNone(env.render())
                    else:
                        np.testing.assert_array_equal(env.render(seat=1)[150, 200], (0, 0, 255))
                    for view, metadata in zip((obs,) if count == 1 else obs,
                                              (info,) if count == 1 else info, strict=True):
                        self.assertTrue(env.observation_space.contains(view))
                        self.assertNotIn("screen_jpeg", metadata)
                    for i, link in enumerate(self.links[-count:]):
                        link.result = "victory" if i else "defeat"
                    env.step(*action)
                    env.reset(seed=1)
                init, live, terminal, restart = map(json.loads, path.read_text(encoding="utf-8").splitlines())
                for seat in range(count):
                    for row in (init, terminal, restart):
                        self.assertIsNone(row["players"][seat]["screen_jpeg"])
                    self.check_jpeg(live["players"][seat], seat)
                    self.assertEqual(live["players"][seat]["action"], 0)
                    self.assertNotIn("screen_jpeg", live["players"][seat]["state"])

    def test_bad_screen_header_closes_both_workers(self):
        with BattleDuel(".", features=SMALL, render_mode="rgb_array") as env:
            env.reset(seed=0)
            env.step(0, 0)
            self.links[1].inject = {"rgb565le": 4}
            with self.assertRaises(RuntimeError):
                env.render(seat=1)
            self.assertTrue(all(link.closed for link in self.links))
            with self.assertRaises(gym.error.ResetNeeded):
                env.render()

    def test_gym_and_seeded_hot_resets(self):
        with BattleEnv(".", features=SMALL) as env:
            check_env(env, skip_render_check=True)
            first, info = env.reset(seed=200)
            self.assertTrue(info["match"]["fog"])
            env.step(0)
            again, next_info = env.reset(seed=200)
            self.assertEqual(info, next_info)
            for key in first:
                np.testing.assert_array_equal(first[key], again[key])
            self.assertEqual(len(self.links), 1)
            self.assertIn(("send", 0, "reset 200"), self.events)

    def test_gym_vector_workers_have_independent_frames_and_seeds(self):
        create = partial(BattleEnv, ".", features=SMALL)
        env = gym.vector.SyncVectorEnv([create, create])
        try:
            initial, infos = env.reset(seed=[17, 93])
            self.assertEqual(initial["action_mask"].shape, (2, 8))
            np.testing.assert_array_equal(infos["seed"], [17, 93])
            # Gym packs nested lists into object arrays. Mutating one must
            # not rewrite the episode, including a later hot reset.
            infos["match"]["spawn"][0][0] = 999
            infos["match"]["size"][0][0] = 0
            _, rewards, terminated, truncated, infos = env.step(np.array([0, 0]))
            np.testing.assert_array_equal(infos["frame"], [12, 12])
            self.assertFalse(rewards.any() or terminated.any() or truncated.any())
            again, _ = env.reset(seed=[17, 93])
            np.testing.assert_array_equal(initial["stats"], again["stats"])
            self.assertEqual(len(self.links), 2)
        finally:
            env.close()

    def test_masked_slots_wait_and_out_of_range_does_not_advance(self):
        with BattleEnv(".", features=SMALL) as env:
            with self.assertRaises(gym.error.ResetNeeded):
                env.step(0)
            obs, _ = env.reset(seed=5)
            np.testing.assert_array_equal(env.action_masks(), obs["action_mask"])
            self.assertNotIn(("stop", 10), env.features.candidates)
            count = len(self.events)
            for bad in (-1, 8, np.bool_(True), 1.0, [1]):
                with self.assertRaises(ValueError):
                    env.step(bad)
            self.assertEqual(count, len(self.events))
            _, _, _, _, info = env.step(env.features.candidates.index(None))
            self.assertTrue(info["invalid_action"])
            self.assertEqual(info["actions"], ())
            self.assertIn(("send", 0, "step 12"), self.events)
            idx = env.features.candidates.index(("deploy", 10))
            _, _, _, _, info = env.step(np.array(idx))
            self.assertFalse(info["invalid_action"])
            self.assertEqual((info["actions"], info["orders"]), ((("deploy", 10),), (None,)))
            self.assertIn(("send", 0, "step 12\tdeploy 10"), self.events)
            with self.assertRaises(PermissionError):
                env.world()

    def test_time_limit_keeps_observation_and_natural_end_hides_observer_mode(self):
        with BattleEnv(".", features=SMALL, ticks=12, max_frames=17) as env:
            env.reset(seed=0)
            env.step(0)
            obs, reward, done, limit, info = env.step(0)
            self.assertEqual((reward, done, limit), (0.0, False, True))
            self.assertTrue(obs["own"].any())
            self.assertEqual((info["requested"], info["advanced"], info["frame"]), (5, 5, 17))
            with self.assertRaises(gym.error.ResetNeeded):
                env.step(0)
            env.reset(seed=1)
            link = self.links[0]
            link.result, link.extra = "defeat", 78
            obs, reward, done, limit, info = env.step(0)
            self.assertEqual((reward, done, limit), (-1.0, True, False))
            self.assertEqual((info["requested"], info["advanced"], info["frame"]), (12, 90, 90))
            self.assertEqual(info["report"]["elimination_frame"], 12)
            self.assertTrue(env.observation_space.contains(obs))
            self.assertFalse(obs["own"].any() or obs["map"].any())
            self.assertEqual(env.action_masks().sum(), 1)
            self.assertEqual(self.events[-1], ("read", 0, "step 12"))
            with self.assertRaises(gym.error.ResetNeeded):
                env.step(0)
            _, info = env.reset(seed=2)
            self.assertEqual((info["seed"], info["frame"], len(self.links)), (2, 0, 1))

    def test_record_is_exclusive_post_step_and_omits_private_labels_by_default(self):
        with TemporaryDirectory() as directory:
            path = Path(directory) / "samples.jsonl"
            with BattleEnv(".", features=SMALL, record=path, labels=True, max_frames=5,
                           reward_bonus=lambda prev, cmds, state, end, limit: 0.25 if limit else 0) as env:
                with self.assertRaises(RuntimeError):
                    env.world()
                obs, info = env.reset(seed=1)
                self.assertNotIn("world", obs)
                self.assertNotIn("world", info)
                self.assertTrue(env.world(terrain=True)["objects"][0]["hidden"])
                action = env.features.candidates.index(("deploy", 10))
                _, reward, _, _, info = env.step(action)
                self.assertEqual(reward, 0.25)
                self.assertNotIn("world", info)
                env.reset(seed=2)
                env.step(env.features.candidates.index(None))
                text = path.read_text(encoding="utf-8")
            self.assertNotIn("hidden", text)
            init, placed, second, invalid = map(json.loads, text.splitlines())
            self.assertEqual([row["episode"] for row in (init, placed, second, invalid)], [1, 1, 2, 2])
            self.assertIsNone(init["players"][0]["action"])
            self.assertEqual(placed["format"], "ra2.battle.v1")
            self.assertTrue(placed["truncated"])
            player = placed["players"][0]
            self.assertEqual((player["state"]["frame"], placed["advanced"], placed["requested"]), (5, 5, 5))
            self.assertEqual((player["action"], player["actions"], player["reward"]), (action, [["deploy", 10]], 0.25))
            self.assertEqual(second["players"][0]["match"]["seed"], 2)
            self.assertTrue(invalid["players"][0]["invalid_action"])
            self.assertEqual(invalid["players"][0]["actions"], [])
            with self.assertRaises(FileExistsError), BattleEnv(".", record=path) as env:
                env.reset(seed=3)
            self.assertEqual(text, path.read_text(encoding="utf-8"))

    def test_duel_sends_both_orders_before_reading_and_uses_zero_sum_bonus(self):
        calls = []

        def bonus(prev, commands, cur, done, limit):
            calls.append((commands, cur["result"], done, limit))
            return prev["obs"]["money"] / 1000

        with TemporaryDirectory() as directory:
            path = Path(directory) / "joint.jsonl"
            with BattleDuel(".", features=SMALL, labels=True, record=path, record_world=True,
                            reward_bonus=bonus) as env:
                views, infos = env.reset(seed=31)
                self.assertEqual(self.events[:2], [("open", 0), ("open", 1)])
                self.assertEqual(infos[0]["match"]["player"], infos[1]["match"]["enemy"])
                self.assertTrue(all(env.observation_space.contains(v) for v in views))
                self.assertFalse(np.array_equal(*env.action_masks()))
                self.assertEqual(env.world(seat=1)["seat"], 1)
                with self.assertRaises(ValueError):
                    env.world(seat=2)
                left, right = env.features
                red = left.candidates.index(("deploy", 10))
                blue = right.candidates.index(("produce", "POWER"))
                n = len(self.events)
                with self.assertRaises(ValueError):
                    env.step(red, 8)
                self.assertEqual(n, len(self.events))
                self.links[0].result, self.links[1].result = "victory", "defeat"
                obs, rewards, done, limit, infos = env.step(red, blue)
                self.assertEqual([event[:2] for event in self.events[n:n+4]],
                                 [("send", 0), ("send", 1), ("read", 0), ("read", 1)])
                self.assertEqual((rewards, done, limit), ((0.5, -0.5), True, False))
                self.assertEqual(calls, [((("deploy", 10),), "victory", True, False),
                                         ((("produce", "POWER"),), "defeat", True, False)])
                self.assertTrue(all(not o["own"].any() for o in obs))
                self.assertTrue(all("world" not in i for i in infos))
                n = len(self.events)
                env.reset(seed=32)
                self.assertEqual(self.events[n:n+2], [("send", 0, "reset 32"), ("send", 1, "reset 32")])
                self.assertEqual(len(self.links), 2)
            initial, terminal, _ = map(json.loads, path.read_text(encoding="utf-8").splitlines())
            self.assertEqual(len(initial["players"]), 2)
            self.assertTrue(terminal["world"]["terrain"] and terminal["world"]["objects"][0]["hidden"])
            self.assertEqual([p["reward"] for p in terminal["players"]], list(rewards))

    def test_failures_close_both_seats_and_require_new_reset(self):
        for error in ("aborted", "desync", "timeout", "nan"):
            with self.subTest(error=error):
                bonus = (lambda *_: float("nan")) if error == "nan" else None
                with BattleDuel(".", features=SMALL, reward_bonus=bonus) as env:
                    env.reset(seed=42)
                    a, b = self.links[-2:]
                    if error == "aborted":
                        a.result = b.result = "aborted"
                    elif error == "desync":
                        b.result = "victory"
                    elif error == "timeout":
                        b.inject = TimeoutError("missing peer")
                    expected = {"timeout": TimeoutError, "nan": ValueError}.get(error, RuntimeError)
                    with self.assertRaises(expected):
                        env.step(0, 0)
                    self.assertTrue(a.closed and b.closed)
                    with self.assertRaises(gym.error.ResetNeeded):
                        env.step(0, 0)
                    env.reset(seed=43)
                    self.assertIsNot(self.links[-1], b)

    def test_draw_and_bad_joint_reset(self):
        with BattleDuel(".", features=SMALL) as env:
            env.reset(seed=10)
            a, b = self.links
            a.result = b.result = "draw"
            _, rewards, done, limit, _ = env.step(0, 0)
            self.assertEqual((rewards, done, limit), ((0.0, 0.0), True, False))
            b.inject = dict(result="running", frame=0, orders=[], seed=11, obs={}, production={})
            with self.assertRaises(RuntimeError):
                env.reset(seed=12)
            self.assertTrue(a.closed and b.closed)
            with self.assertRaises(gym.error.ResetNeeded):
                env.step(0, 0)

    def test_stale_world_response_invalidates_the_episode(self):
        with BattleEnv(".", features=SMALL, labels=True) as env:
            env.reset(seed=0)
            link = self.links[0]
            link.inject = {"frame": 100, "objects": []}
            with self.assertRaises(RuntimeError):
                env.world()
            self.assertTrue(link.closed)
            with self.assertRaises(gym.error.ResetNeeded):
                env.step(0)

    def test_process_exit_status_does_not_override_an_active_error(self):
        exit_endpoint = Endpoint.__exit__

        def nonzero(link, error, *rest):
            exit_endpoint(link, error, *rest)
            if error is None:
                raise RuntimeError("nonzero exit")

        with patch.object(Endpoint, "__exit__", nonzero):
            for operation in ("reset", "step", "world", "caller"):
                with (self.subTest(operation=operation), self.assertRaisesRegex(TimeoutError, "no reply"),
                      BattleEnv(".", labels=True, features=SMALL) as env):
                    env.reset(seed=77)
                    self.links[-1].inject = TimeoutError("no reply")
                    if operation == "caller":
                        raise TimeoutError("no reply")
                    if operation == "step":
                        env.step(0)
                    else:
                        getattr(env, operation)()
            with self.assertRaisesRegex(RuntimeError, "nonzero exit"), BattleEnv(".", features=SMALL) as env:
                env.reset(seed=77)

    def test_reusable_process_rejects_malformed_transitions(self):
        running = dict(frame=12, result="running", orders=[None])
        cases = [dict(running, obs={}), dict(running, production={}),
                 dict(running, orders=[True], obs={}, production={}),
                 dict(running, result="victory")]
        for broken in cases:
            with self.subTest(broken=broken), game.Battle(".", reusable=True, survey_ticks=0) as worker:
                self.links[-1].inject = broken
                with self.assertRaises(RuntimeError):
                    worker.step([("deploy", 10)])
                self.assertIsNone(worker.state)

    def test_invalid_record_and_reward_options(self):
        for options in ({"ticks": 0}, {"max_frames": True}, {"record_world": True, "labels": True},
                        {"record_world": True, "record": "unused"}, {"record_world": 1},
                        {"render_mode": "human"}, {"record_screen": True}, {"record_screen": 1}):
            with self.subTest(options=options), self.assertRaises(ValueError):
                BattleEnv(".", features=SMALL, **options)
        with self.assertRaises(TypeError):
            BattleEnv(".", features=SMALL, reward_bonus=0)


if __name__ == "__main__":
    unittest.main()
