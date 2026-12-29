# SPDX-License-Identifier: GPL-3.0-or-later
"""Protocol and strategy tests. --game-dir also exercises a local installation."""
import argparse
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from linux.ai.skirmish import Battle, list_maps  # noqa: E402
from linux.ai.skirmish.commander import Commander  # noqa: E402
from linux.ai.skirmish.game import encode, ENGINE  # noqa: E402
from linux.ai.skirmish.video import recording  # noqa: E402

EXE = ENGINE
DATA = None
MATCH = {"spawn": [35, 70], "other_spawn": [70, 35]}


class PlayerTests(unittest.TestCase):
    def test_protocol(self):
        self.assertEqual(encode(("produce", "NAPOWR")), "produce NAPOWR")
        self.assertEqual(encode(("place",)), "place")
        self.assertEqual(encode(("move", 9, 0, 2)), "move 9 0 2")
        for action in [("world",), ("move", 1, -1, 0), ("attack", True, 1), ("produce", "E2\tplace"),
                       ("stop\nquit", 1), ("place", 3), ("stop", 2**31)]:
            with self.assertRaises(ValueError):
                encode(action)
        with self.assertRaises(ValueError):
            Battle(".", seed=-1)

    def test_invalid_game_does_not_fall_back_to_trial(self):
        with TemporaryDirectory() as temp:
            with self.assertRaisesRegex(RuntimeError, "cannot open installation directory"):
                list_maps(Path(temp) / "missing", engine=EXE)
            with self.assertRaisesRegex(RuntimeError, "missing RA2MD.MIX"):
                list_maps(temp, engine=EXE)
            bad = subprocess.run([EXE, "--game-dir", temp, "--bot-skirmish", "--seed", "-1"],
                                 capture_output=True, timeout=5)
            self.assertEqual(bad.returncode, 64)

    def test_existing_recording_is_protected(self):
        with TemporaryDirectory() as temp:
            output = Path(temp) / "existing.mp4"
            output.write_bytes(b"keep")
            with self.assertRaises(FileExistsError), recording(output):
                self.fail("opened an existing video")
            self.assertEqual(output.read_bytes(), b"keep")

    def test_visible_orders_only(self):
        bot = Commander(MATCH)
        self.assertEqual(bot.decide({"frame": 0, "obs": {"input_locked": True}}), [])
        soldier = dict(id=1, name="E2", x=31, y=70, kind="infantry", armed=True, controllable=True, mission=5)
        target = dict(id=8, x=32, y=70, name="E1", kind="infantry", health="green", airborne=False)
        obs = dict(own=[soldier], input_locked=False, contacts=[target, dict(target, id=9, health="red")])
        production = dict(available=[], busy={"infantry": None, "unit": None, "building": None}, ready=None)
        state = dict(frame=900, obs=obs, production=production)
        self.assertEqual(bot.decide(state), [("attack", 1, 9)])
        obs["contacts"] = [dict(target, airborne=True)]
        self.assertEqual(bot.decide(state), [("move", 1, *MATCH["other_spawn"])])
        soldier["controllable"] = False
        self.assertEqual(bot.decide(state), [])

    def test_siege_uses_spotted_buildings(self):
        bot = Commander(MATCH)
        launcher = dict(id=1, name="V3", x=31, y=70, kind="vehicle", armed=True, controllable=True, mission=5)
        bunker = dict(id=8, x=52, y=47, name="GAPILL", kind="building", health="green", airborne=False)
        obs = dict(own=[launcher], input_locked=False, contacts=[bunker, dict(bunker, id=9, name="GAPILE", x=62)])
        production = dict(available=["NARADR", "HTNK"], busy={"infantry": None, "unit": None, "building": None},
                          ready=None)
        state = dict(frame=10800, obs=obs, production=production)
        self.assertEqual(bot.decide(state), [("produce", "NARADR"), ("produce", "HTNK"), ("attack", 1, 9)])
        production["available"] = ["HTNK", "V3"]
        self.assertEqual(bot.decide(state), [("produce", "V3")])
        obs["contacts"] = []
        self.assertEqual(bot.decide(state), [("produce", "HTNK"), ("move", 1, *MATCH["other_spawn"])])


class InstalledTests(unittest.TestCase):
    def setUp(self):
        if DATA is None:
            self.skipTest("requires --game-dir")

    def test_catalog_and_swap(self):
        fields = list_maps(DATA, engine=EXE)
        match = next(m for m in fields if m["map"].lower() == "dunepatr.map")
        with Battle(DATA, engine=EXE, map_name=match["map"], swap=True) as game:
            self.assertEqual(game.match["spawn"], match["other_spawn"])
            self.assertEqual(game.match["other_spawn"], match["spawn"])
            self.assertEqual(game.match["difficulty"], 0)
        with self.assertRaisesRegex(RuntimeError, "no matching official"):
            with Battle(DATA, engine=EXE, map_name="../unknown.map"):
                self.fail("arbitrary map accepted")

    def test_lock_and_command_checks(self):
        with Battle(DATA, engine=EXE) as game:
            obs = game.state["obs"]
            self.assertTrue(obs["input_locked"])
            self.assertFalse(obs["contacts"])
            truck = next(u["id"] for u in obs["own"] if u["kind"] == "mcv")
            tank = next(u["id"] for u in obs["own"] if u["kind"] == "vehicle")
            accepted = game.step([("deploy", truck)], ticks=4)
            self.assertEqual(accepted["orders"], ["input_locked"])
            self.assertFalse(accepted["obs"]["input_locked"])
            self.assertNotIn("report", accepted)
            with self.assertRaises(ValueError):
                game.step([("stop", tank)] * 65)
            self.assertEqual(game.state["frame"], 4)
            moved = game.step([("produce", "UNKNOWN"), ("place",), ("attack", tank, 999999),
                               ("stop", 999999), ("move", tank, 2**31-1, 1), ("deploy", truck)], ticks=120)
            self.assertEqual(moved["orders"], ["unknown_type", "not_ready", "unknown_contact",
                                                "invalid_unit", "out_of_bounds", None])
            self.assertIn("NACNST", {u["name"] for u in moved["obs"]["own"]})
            self.assertIn("NAPOWR", moved["production"]["available"])

    def test_full_battle(self):
        with Battle(DATA, engine=EXE) as game:
            bot = Commander(game.match)
            seen = placed = False
            while game.state["result"] == "running" and game.state["frame"] < 36000:
                state = game.state
                self.assertNotIn("report", state)
                for contact in state["obs"]["contacts"]:
                    seen = True
                    self.assertEqual(set(contact), {"x", "y", "kind", "name", "id", "health", "airborne"})
                    self.assertIn(contact["health"], ("green", "yellow", "red"))
                placed |= any(o["name"] == "NAPOWR" for o in state["obs"]["own"])
                game.step(bot.decide(state))
            self.assertTrue(seen and placed)
            self.assertIn(game.state["result"], ("victory", "defeat"))
            self.assertNotIn("obs", game.state)
            report = game.state["report"]
            self.assertGreaterEqual(report["ai_enabled_frame"], 0)
            self.assertGreater(report["ai_peak_buildings"], 1)
            self.assertGreater(report["computer"]["built"], 0)
            self.assertGreaterEqual(game.state["frame"], report["elimination_frame"])
            self.assertTrue(report["computer" if game.state["result"] == "victory" else "player"]["defeated"])
            with self.assertRaises(RuntimeError):
                game.step([])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", default=ENGINE, type=Path)
    parser.add_argument("--game-dir", type=Path)
    args, rest = parser.parse_known_args()
    EXE, DATA = args.engine.resolve(), args.game_dir
    unittest.main(argv=[sys.argv[0], *rest])
