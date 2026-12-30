# SPDX-License-Identifier: GPL-3.0-or-later
"""Protocol and strategy tests. --game-dir also exercises a local installation."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from linux.ai.skirmish import Battle, Commander, list_countries, list_maps, play  # noqa: E402
from linux.ai.skirmish import __main__ as driver  # noqa: E402
from linux.ai.skirmish.economy import ALLIED, SOVIET, YURI, build  # noqa: E402
from linux.ai.skirmish.game import encode, ENGINE  # noqa: E402
from linux.ai.skirmish.tactics import Tactics  # noqa: E402
from linux.ai.skirmish.video import recording  # noqa: E402

EXE = ENGINE
BOOTSTRAP = None
DATA = None
MATCH = {"spawn": [35, 70], "other_spawn": [70, 35], "player": "Russians", "player_side": "Nod"}


def weapon(**change):
    return dict(slot=0, damage=20, burst=1, rof=25, range=6, min_range=0, ag=True, aa=False,
                mind_control=False, psychic_damage=False, never_use=False, verses=[1, 0.1]) | change


def equipment(*weapons, armor=0):
    return dict(weapons=list(weapons), elite_weapons=[], armor=armor, air_range_bonus=0)


def fighter(name, **change):
    return dict(id=1, name=name, x=31, y=70, kind="infantry", armed=True, controllable=True, mission=5,
                elite=False, deployed=False, can_deploy=False, controlled=0, targets=[[8, 0], [9, 0]]) | change


def target(**change):
    return dict(id=8, x=32, y=70, name="E1", kind="infantry", health="green", airborne=False) | change


class PlayerTests(unittest.TestCase):
    def test_protocol(self):
        self.assertEqual(encode(("produce", "NAPOWR")), "produce NAPOWR")
        self.assertEqual(encode(("place",)), "place")
        self.assertEqual(encode(("capture", 2, 8)), "capture 2 8")
        self.assertEqual(encode(("move", 9, 0, 2)), "move 9 0 2")
        for action in [("world",), ("move", 1, -1, 0), ("attack", True, 1), ("produce", "E2\tplace"),
                       ("stop\nquit", 1), ("place", 3), ("stop", 2**31), ("capture", 1), ("capture", True, 1)]:
            with self.assertRaises(ValueError):
                encode(action)
        with self.assertRaises(ValueError):
            Battle(".", seed=-1)
        for invalid in [dict(swap="False"), dict(map_name=""), dict(map_name=42), dict(engine=None)]:
            with self.assertRaises(ValueError):
                Battle(".", **invalid)

    def test_app_bundle_and_game_paths_are_single_arguments(self):
        with TemporaryDirectory(prefix="SDK test ") as temp:
            app = Path(temp) / "Renamed RA2.app"
            binary = app / "Contents/MacOS/RA2"
            binary.parent.mkdir(parents=True)
            binary.touch()
            game = Path(temp) / "Game files"
            for engine in (app, binary):
                args = Battle(game, engine=engine).link.args
                self.assertEqual(args[:4], [binary.resolve(), "--game-dir", game.resolve(), "--bot-skirmish"])

    def test_tracking_uses_a_unit_type_and_does_not_require_a_recording(self):
        args = Battle(".", engine=EXE, follow="boris").link.args
        self.assertEqual(args[args.index("--follow") + 1], "BORIS")
        self.assertNotIn("--capture-fd", args)
        for invalid in ("", "a b", "--swap", "X" * 33, True):
            with self.assertRaises(ValueError):
                Battle(".", engine=EXE, follow=invalid)

    def test_process_lifetime(self):
        game = Battle(".", engine=EXE)
        with patch.object(game, "link") as proc:
            proc.receive.return_value = {"match": {"difficulty": 1, "ai_triggers": 0}, "result": "running"}
            with self.assertRaises(RuntimeError):
                with game:
                    self.fail("invalid match")
            self.assertIsNone(game.state)
            proc.receive.return_value = {"match": {"difficulty": 0, "ai_triggers": 1}, "result": "running"}
            with game:
                with self.assertRaisesRegex(RuntimeError, "already open"):
                    with game:
                        self.fail("replaced an active match")
            self.assertIsNone(game.state)
            self.assertEqual((proc.__enter__.call_count, proc.__exit__.call_count), (2, 2))

    def test_timeout_invalidates_only_after_sending(self):
        game = Battle(".", engine=EXE)
        with patch.object(game, "link") as proc:
            info = {"match": {"difficulty": 0, "ai_triggers": 5}, "result": "running", "frame": 0}
            proc.receive.side_effect = [info, TimeoutError("no reply"), info, {"orders": [], "frame": 12}]
            proc.proc.stdin.write.side_effect = len
            with game:
                with self.assertRaises(ValueError):
                    game.step([("unknown",)])
                self.assertEqual(game.state["frame"], 0)
                with self.assertRaises(TimeoutError):
                    game.step()
                with self.assertRaisesRegex(RuntimeError, "No active match"):
                    game.step()
                with self.assertRaisesRegex(RuntimeError, "already open"):
                    with game:
                        self.fail("reopened a timed-out battle")
            with game:
                with self.assertRaisesRegex(RuntimeError, "Inconsistent"):
                    game.step()
                self.assertIsNone(game.state)
            self.assertEqual(proc.proc.stdin.write.call_count, 2)

    def test_invalid_game_does_not_fall_back_to_trial(self):
        with TemporaryDirectory() as temp:
            with self.assertRaisesRegex(RuntimeError, "cannot open installation directory"):
                list_maps(Path(temp) / "missing", engine=EXE)
            with self.assertRaisesRegex(RuntimeError, "missing RA2MD.MIX"):
                list_maps(temp, engine=EXE)
            program = Battle(temp, engine=EXE).link.args[0]
            bad = subprocess.run([program, "--game-dir", temp, "--bot-skirmish", "--seed", "-1"],
                                 capture_output=True, timeout=5)
            self.assertEqual(bad.returncode, 64)

    def test_existing_recording_is_protected(self):
        with TemporaryDirectory() as temp:
            output = Path(temp) / "existing.mp4"
            output.write_bytes(b"keep")
            with self.assertRaises(FileExistsError), recording(output):
                self.fail("opened an existing video")
            self.assertEqual(output.read_bytes(), b"keep")
            with self.assertRaises(ValueError):
                play(temp, video=output, record=output)
            with self.assertRaises(ValueError):
                play(temp, ticks=4097)
            with self.assertRaises(ValueError):
                play(temp, limit=0)

    def test_visible_orders_only(self):
        bot = Commander(MATCH, arsenal={"E2": equipment(weapon())})
        self.assertEqual(bot.decide({"frame": 0, "obs": {"input_locked": True}}), [])
        soldier = fighter("E2")
        obs = dict(own=[soldier], input_locked=False, contacts=[target(), target(id=9, health="red")])
        production = dict(available=[], busy={"infantry": None, "unit": None, "building": None}, ready=None)
        state = dict(frame=900, obs=obs, production=production)
        self.assertEqual(bot.decide(state), [("attack", 1, 9)])
        obs["contacts"] = [target(airborne=True)]
        soldier["targets"] = [[8, 0]]
        self.assertEqual(bot.decide(state), [("move", 1, *MATCH["other_spawn"])])
        soldier["controllable"] = False
        self.assertEqual(bot.decide(state), [])

    def test_siege_uses_spotted_buildings(self):
        bot = Commander(MATCH, arsenal={"V3": equipment(weapon(min_range=5, range=18))})
        launcher = fighter("V3", kind="vehicle")
        bunker = dict(id=8, x=52, y=47, name="GAPILL", kind="building", health="green", airborne=False)
        own = [launcher] + [fighter(n, controllable=False, armed=False, kind="building")
                            for n in ("NACNST", "NAWEAP", "NAPOWR", "NAPOWR", "NAHAND", "NAREFN", "NAREFN")]
        obs = dict(own=own, input_locked=False, contacts=[bunker, dict(bunker, id=9, name="GAPILE", x=62)])
        production = dict(available=["NARADR", "HTNK"], busy={"infantry": None, "unit": None, "building": None},
                          ready=None)
        state = dict(frame=10800, obs=obs, production=production)
        self.assertEqual(bot.decide(state), [("produce", "NARADR"), ("produce", "HTNK"), ("attack", 1, 9)])
        production["available"] = ["HTNK", "V3"]
        self.assertEqual(bot.decide(state), [("produce", "V3")])
        obs["contacts"] = [dict(bunker, x=30, y=70)]
        launcher["targets"] = [[8, 0]]
        self.assertIn(("move", 1, *MATCH["spawn"]), bot.decide(state))
        obs["contacts"] = []
        launcher["targets"] = []
        self.assertNotIn("attack", [cmd[0] for cmd in bot.decide(state)])

    def test_weapons_armor_and_flight(self):
        # The engine tells us which actual slot would fire at each contact.
        catalog = {"E1": equipment(), "ARMOR": equipment(armor=1),
                   "DUAL": equipment(weapon(), weapon(slot=1, ag=False, aa=True, verses=[1, 1])),
                   "AP": equipment(weapon(verses=[0.1, 1]))}
        tactics = Tactics(catalog)
        choices = {8: target(), 9: target(id=9, name="ARMOR", kind="vehicle")}
        self.assertEqual(tactics.target(fighter("DUAL"), choices)["id"], 8)
        self.assertEqual(tactics.target(fighter("AP"), choices)["id"], 9)
        choices[9]["airborne"] = True
        self.assertEqual(tactics.target(fighter("DUAL", targets=[[8, 0], [9, 1]]), choices)["id"], 9)
        self.assertIsNone(tactics.target(fighter("AP", targets=[[9, 0]]), choices))
        self.assertIsNone(tactics.target(fighter("DUAL", targets=[]), choices))

    def test_deploy_only_in_reach(self):
        tactics = Tactics({"GGI": equipment(weapon(), weapon(slot=1, range=8, min_range=1))})
        guard = fighter("GGI", can_deploy=True)
        self.assertFalse(tactics.deploy(guard, [target()]))
        self.assertFalse(tactics.deploy(guard, [target(x=45, kind="vehicle")]))
        self.assertTrue(tactics.deploy(guard, [target(x=36, kind="vehicle")]))
        self.assertFalse(tactics.deploy(dict(guard, deployed=True), [target(x=36, kind="vehicle")]))

    def test_engineers_split_targets(self):
        bot = Commander(MATCH, arsenal={})
        sights = {8: target(kind="building", name="GACNST"), 9: target(id=9, kind="building", name="GAPILE")}
        engineer = fighter("SENGINEER", captures=[8, 9], armed=False)
        assigned = set()
        self.assertEqual(bot.capture(1800, engineer, sights, assigned), ("capture", 1, 8))
        self.assertEqual(bot.capture(1800, dict(engineer, id=2), sights, assigned), ("capture", 2, 9))
        self.assertIsNone(bot.capture(600, dict(engineer, captures=[]), {}, set()))

    def test_unsupported_tank_has_a_more_urgent_ground_threat(self):
        bot = Commander(MATCH, strategy="combined", arsenal={
            "MTNK": equipment(weapon(range=5)),
            "NASAM": equipment(weapon(ag=False, aa=True)),
            "GAPILL": equipment(weapon(range=5)),
        })
        tank = fighter("MTNK", kind="vehicle")
        contacts = {8: target(name="NASAM", kind="building", x=37),
                    9: target(id=9, name="GAPILL", kind="building", x=35)}
        bot.support.threats.add(8)
        self.assertEqual(bot.combat(1200, tank, contacts, False), ("attack", 1, 9))
        bot.cover = [tank, fighter("MTNK", id=2, x=33)]
        self.assertEqual(bot.combat(1212, tank, contacts, False), ("attack", 1, 8))
        bot.cover = [tank]
        contacts[8]["health"] = "red"
        self.assertEqual(bot.combat(1224, tank, contacts, False), ("attack", 1, 8))
        contacts[8]["health"] = "green"
        contacts[9]["x"] = 50
        self.assertEqual(bot.combat(1236, tank, contacts, False), ("attack", 1, 8))

    def test_raiders_protect_live_missions(self):
        bot = Commander(MATCH, arsenal={"TANY": equipment(weapon()), "GHOST": equipment(weapon()),
                                        "BORIS": equipment(weapon(), weapon(slot=1, range=9))})
        contacts = {8: target(name="GACNST", kind="building", x=38), 9: target(id=9, name="ENGINEER")}
        for name in ("TANY", "GHOST"):
            self.assertIsNone(bot.combat(1020, fighter(name, mission=17), contacts, False))
        boris = fighter("BORIS", mission=1, target=8, targets=[[8, 1], [9, 0]])
        self.assertIsNone(bot.combat(1020, boris, contacts, False))
        # An enemy disappearing into shroud releases the designation.
        self.assertEqual(bot.combat(1032, dict(boris, targets=[[9, 0]], target=None), {9: contacts[9]}, False),
                         ("attack", 1, 9))

    def test_shoot_an_in_range_dog_before_running_to_a_building(self):
        bot = Commander(MATCH, arsenal={"TANY": equipment(weapon())})
        tanya = fighter("TANY", targets=[[8, 0], [9, 0], [10, 0]])
        contacts = {8: target(name="GACNST", kind="building", x=39),
                    9: target(id=9), 10: target(id=10, name="ADOG", x=36)}
        self.assertEqual(bot.combat(600, tanya, contacts, False), ("attack", 1, 10))
        contacts[10]["x"] = 42
        self.assertEqual(bot.combat(612, tanya, contacts, False), ("attack", 1, 9))

    def test_hold_a_raid_until_supported_or_the_wait_expires(self):
        bot = Commander(MATCH, arsenal={"GHOST": equipment(weapon()), "E1": equipment(weapon())})
        commando = fighter("GHOST", targets=[[8, 0]])
        contacts = {8: target(name="GACNST", kind="building", x=75), 9: target(id=9, x=70),
                    10: target(id=10, name="DOG", x=71)}
        self.assertIsNone(bot.combat(600, commando, contacts, False))
        bot.last[1] = ("move", 1, 75, 70), 600
        self.assertEqual(bot.combat(612, dict(commando, mission=2), contacts, False), ("stop", 1))
        bot.last[1] = ("stop", 1), 612
        self.assertIsNone(bot.combat(624, dict(commando, mission=2), contacts, False))
        self.assertEqual(bot.combat(7800, commando, contacts, False), ("attack", 1, 8))
        bot.cover = [fighter("E1", id=i, x=64) for i in (2, 3, 4)]
        self.assertEqual(bot.combat(7812, commando, contacts, False), ("attack", 1, 8))
        bot.cover = []
        self.assertIsNone(bot.combat(7824, commando, contacts, False))
        contacts[9]["name"] = "ENGINEER"
        self.assertEqual(bot.combat(7836, commando, contacts, False), ("attack", 1, 8))

    def test_stalled_raider_changes_targets_and_skips_the_blocked_approach(self):
        bot = Commander(MATCH, arsenal={"TANY": equipment(weapon())})
        commando = fighter("TANY")
        contacts = {8: target(name="GACNST", kind="building", x=59),
                    9: target(id=9, name="GAPILE", kind="building", x=62)}
        self.assertEqual(bot.combat(900, commando, contacts, False), ("attack", 1, 8))
        commando["x"] += 1
        self.assertEqual(bot.combat(1080, commando, contacts, False), ("attack", 1, 8))
        self.assertEqual(bot.combat(1260, commando, contacts, False), ("attack", 1, 9))
        # A fallback move to the same blocked building would undo the skip.
        self.assertIsNone(bot.combat(1440, commando, contacts, False))
        self.assertEqual(bot.combat(1980, commando, contacts, False), ("attack", 1, 8))

    def test_failed_deployment_allows_time_to_reposition(self):
        bot = Commander(MATCH, arsenal={"E1": equipment(weapon(), weapon(slot=1, range=6))})
        unit = fighter("E1", targets=[], can_deploy=True, last_shot=-1)
        contacts = {8: target(kind="building", name="GACNST")}
        self.assertEqual(bot.combat(1000, unit, contacts, False), ("deploy", 1))
        deployed = dict(unit, deployed=True)
        self.assertIsNone(bot.combat(1012, deployed, contacts, False))
        self.assertEqual(bot.combat(1048, deployed, contacts, False), ("deploy", 1))
        self.assertEqual(bot.combat(1108, unit, contacts, False)[0], "move")
        self.assertEqual(bot.combat(1456, unit, contacts, False), ("deploy", 1))
        self.assertFalse(bot.tactics.deploy(unit, [target(airborne=True)]))

    def test_threat_and_mind_control(self):
        catalog = {"E1": equipment(), "E2": equipment(weapon()), "TTNK": equipment(weapon(damage=90)),
                   "YURI": equipment(weapon(mind_control=True)), "BRUTE": equipment() | {"immune_psionics": True}}
        bot = Commander(MATCH, arsenal=catalog)
        contacts = {8: target(), 9: target(id=9, name="TTNK", kind="vehicle", x=33)}
        self.assertEqual(bot.tactics.target(fighter("E2"), contacts)["id"], 9)
        captive = fighter("YURI", controlled=1, x=50)
        self.assertEqual(bot.combat(4800, captive, contacts, False), ("move", 1, *MATCH["spawn"]))
        self.assertIsNone(bot.combat(4800, dict(captive, x=34), contacts, False))
        self.assertIsNone(bot.tactics.target(fighter("YURI", targets=[[8, 0]]), {8: target(name="BRUTE")}))

    def test_reinforcements_for_visible_threats(self):
        def reinforcements(army, enemies, extra, money=600):
            own = [dict(name=name, kind="building") for name in (army.yard, army.miner)]
            obs = dict(own=own, contacts=enemies, money=money)
            production = dict(available=[army.tank, army.rifle, army.aa, extra],
                              busy={"infantry": None, "unit": None, "building": None}, ready=None)
            rules = {"HTNK": {"armor": 5}, extra: {"cost": 600}}
            return list(build(army, obs, production, False, rules))

        armor = [target(name="HTNK", kind="vehicle", id=i) for i in range(2)]
        soldiers = [target(id=i) for i in range(5)]
        self.assertIn(("produce", "TNKD"), reinforcements(ALLIED, armor, "TNKD"))
        self.assertNotIn(("produce", "TNKD"), reinforcements(ALLIED, soldiers, "TNKD"))
        self.assertIn(("produce", "SNIPE"), reinforcements(ALLIED, soldiers, "SNIPE"))
        self.assertNotIn(("produce", "SNIPE"), reinforcements(ALLIED, soldiers, "SNIPE", 599))
        self.assertIn(("produce", "DESO"), reinforcements(SOVIET, soldiers, "DESO"))
        self.assertIn(("produce", "VIRUS"), reinforcements(YURI, soldiers, "VIRUS"))
        for army in (ALLIED, SOVIET, YURI):
            self.assertIn(("produce", army.aa), reinforcements(army, [target(airborne=True)], "TNKD"))

    def test_commando_budget_allows_the_miner_and_the_first_engineer(self):
        for army, hero in [(ALLIED, "TANY"), (SOVIET, "BORIS"), (YURI, "YURIPR")]:
            with self.subTest(hero=hero):
                own = [{"name": army.yard, "kind": "building"}]
                obs = dict(own=own, contacts=[], money=1200)
                prod = dict(ready=None, busy={"infantry": None, "building": None, "unit": None},
                            available=[army.rifle, army.tank, army.miner, "IVAN", "SPY", "ENGINEER"])
                rules = {hero: {"cost": 1200}, "IVAN": {"cost": 600}}

                def orders(**extra):
                    return list(build(army, obs, prod, False, rules, strategy="covert",
                                      save_for_hero=True, want_spy=True, **extra))

                self.assertEqual(orders(recruit=True), [("produce", army.miner), ("produce", "ENGINEER")])
                own.append({"name": army.miner, "kind": "vehicle"})
                self.assertEqual(orders(), [])
                prod["available"].append(hero)
                self.assertEqual(orders(), [("produce", hero)])
                obs["money"] -= 1
                self.assertEqual(orders(), [])

    def test_commando_budget_ends_after_hero_or_timeout(self):
        def decide(bot, frame, hero=False):
            own = [fighter("BORIS", controllable=False)] if hero else []
            obs = dict(input_locked=False, own=own, contacts=[], money=800)
            prod = dict(ready=None, busy={"infantry": None, "building": None, "unit": None},
                        available=["E2", "IVAN"])
            return bot.decide(dict(obs=obs, frame=frame, production=prod))

        for trained in (True, False):
            bot = Commander(MATCH | {"player_side": "Nod"}, arsenal={"IVAN": equipment() | {"cost": 600}},
                            strategy="commando")
            self.assertEqual(decide(bot, 6000), [])
            if trained:
                self.assertEqual(decide(bot, 6100, True), [])
            self.assertEqual(decide(bot, 6200 if trained else 14400), [("produce", "IVAN")])
            self.assertFalse(bot.save_for_hero)

    def test_country_series_has_mirrors_and_both_starts(self):
        with TemporaryDirectory() as folder:
            path = Path(folder) / "results.jsonl"
            args = argparse.Namespace(player="all", enemy="ALL", jobs=2, map=None, seed=0, swap=False,
                                      strategy="covert", tank_delay=None, ticks=12, limit=36000,
                                      record=None, video=None, follow=None, both_starts=True,
                                      series=path, game_dir="", engine=EXE)
            countries = [{"name": name} for name in ("A", "B")]

            def play(case):
                outcome = "timeout" if case.swap else ("victory" if case.player == case.enemy else "defeat")
                return dict(result=outcome, match=dict(player=case.player, enemy=case.enemy))

            with (patch.object(driver, "list_countries", return_value=countries), patch.object(driver, "play", play)):
                summary = driver.series(args)
                self.assertEqual((summary["games"], summary["victory"], summary["defeat"], summary["timeout"]),
                                 (8, 2, 2, 4))
                with self.assertRaises(FileExistsError):
                    driver.series(args)
            rows = [json.loads(line) for line in path.read_text().splitlines()]
            self.assertTrue(all(r["strategy"] == "covert" and r["ticks"] == 12 for r in rows))
            self.assertEqual(len({(r["match"]["player"], r["match"]["enemy"], r["swap"]) for r in rows}), 8)

    def test_strategy_selection_preserves_opening_options(self):
        from linux.ai.skirmish import Rendezvous, Volley
        for name, cls in (("rally", Rendezvous), ("volley", Volley), ("auto", Commander)):
            policy = driver.strategy_policy(name, tank_delay=123)
            bot = policy(MATCH | {"player_side": "ThirdSide"}, arsenal={})
            self.assertIs(type(bot), cls)
            self.assertEqual(bot.tank_delay, 123)
        with self.assertRaises(ValueError):
            play(".", strategy="")


class FrameTests(unittest.TestCase):
    def test_ownership_and_temporary_reveal(self):
        if BOOTSTRAP is None:
            self.skipTest("requires the native test harness")
        with TemporaryDirectory(prefix="ra2-frame-") as root:
            fixtures = Path(__file__).resolve().with_name("fixtures.py")
            subprocess.run([sys.executable, "-IB", fixtures, "5000", "hard", "6"],
                           check=True, cwd=root, timeout=20)
            env = dict(os.environ, HOME=root, XDG_CONFIG_HOME=root, SDL_VIDEO_DRIVER="dummy",
                       SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy")
            p = subprocess.run([BOOTSTRAP, "--test-skirmish-frame"], cwd=root, env=env,
                               text=True, capture_output=True, timeout=20)
            self.assertEqual(p.returncode, 0, p.stderr or p.stdout[-1000:])
        views = {}
        for line in p.stdout.splitlines():
            if line.startswith("@view "):
                _, stage, payload = line.split(" ", 2)
                views[stage] = json.loads(payload)
        for stage in ("hidden", "fog", "expired"):
            self.assertEqual(views[stage]["contacts"], [], stage)
        ids = set()
        for stage in ("plain", "revealed", "visible-again"):
            view = views[stage]
            self.assertEqual(len(view["contacts"]), 1, stage)
            uid = view["contacts"][0]["id"]
            ids.add(uid)
            self.assertTrue(any(t == uid for u in view["own"] for t, _ in u["targets"]), stage)
        self.assertEqual(len(ids), 3, "lost contacts must not keep their old identifiers")


class InstalledTests(unittest.TestCase):
    def setUp(self):
        if DATA is None:
            self.skipTest("requires --game-dir")

    def visible_cells(self, state):
        survey = state["survey"]
        self.assertEqual(set(survey), {"runs", "ore", "sites"})
        previous = (0, 0)
        cells = {}
        for y, left, right, surface in survey["runs"]:
            self.assertGreater((y, left), previous)
            self.assertLessEqual(left, right)
            self.assertIn(surface, ("land", "bridge", "water", "blocked"))
            cells.update(((x, y), surface) for x in range(left, right + 1))
            previous = y, right
        self.assertTrue(cells)
        deposits = set()
        for x, y, amount, kind in survey["ore"]:
            self.assertNotIn((x, y), deposits)
            deposits.add((x, y))
            self.assertIn(cells.get((x, y)), ("land", "bridge"))
            self.assertGreater(amount, 0)
            self.assertGreaterEqual(kind, 0)
        for yard, site in survey["sites"].items():
            self.assertIn(yard, state["production"]["available"])
            self.assertIn(tuple(site), cells)
        return cells

    def test_survey_obeys_shroud_and_does_not_advance_time(self):
        # The two public start coordinates are known even under black shroud.
        # Swap the seats to verify visibility follows the local player.
        for swap, interval in [(False, 0), (True, 12)]:
            with self.subTest(swap=swap), Battle(DATA, engine=EXE, swap=swap, survey_ticks=interval) as game:
                state = game.step(ticks=4)
                self.assertEqual("survey" in state, bool(interval))
                self.assertIs(game.survey(), game.survey())
                self.assertIs(game.state, state)
                self.assertEqual(state["frame"], 4)
                cells = self.visible_cells(state)
                self.assertIn(tuple(game.match["spawn"]), cells)
                self.assertNotIn(tuple(game.match["other_spawn"]), cells)
                self.assertFalse(state["obs"]["contacts"])
                self.assertNotIn("survey", game.step(ticks=11))
                self.assertEqual("survey" in game.step(ticks=1), bool(interval))
            with self.assertRaises(RuntimeError):
                game.survey()

    def test_follow_camera_is_part_of_the_match(self):
        with Battle(DATA, engine=EXE, player="Russians", follow="htnk") as game:
            self.assertEqual(game.match["follow"], "HTNK")
            self.assertTrue(any(u["name"] == "HTNK" for u in game.state["obs"]["own"]))
            game.step([], ticks=60)
            self.assertEqual(game.state["result"], "running")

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

    def test_custom_policy_and_finite_limit(self):
        calls = []

        class Probe:
            def __init__(self, match, *, arsenal):
                calls.append((match["player"], "E1" in arsenal))

            def decide(self, state):
                calls.append(state["frame"])
                return []

        with TemporaryDirectory() as folder:
            path = Path(folder) / "probe.jsonl"
            result = play(DATA, engine=EXE, policy=Probe, player="British", enemy="YuriCountry",
                          limit=19, ticks=12, record=str(path))
            self.assertEqual(calls, [("British", True), 0, 12])
            self.assertEqual([json.loads(row)["ticks"] for row in path.read_text().splitlines()], [12, 7, 0])
            self.assertEqual((result["result"], result["frame"], result["report"]), ("timeout", 19, None))
            with self.assertRaises(FileExistsError):
                play(DATA, engine=EXE, record=path)

    def test_countries_and_weapons(self):
        catalog = list_countries(DATA, engine=EXE)
        self.assertEqual(len({c["name"] for c in catalog}), 10)
        self.assertEqual({c["side"] for c in catalog}, {"GDI", "Nod", "ThirdSide"})
        for entry in catalog:
            name = entry["name"]
            with self.subTest(name=name), Battle(DATA, engine=EXE, player=name.lower(), enemy=name) as game:
                self.assertEqual(game.match["player"], name)
                self.assertEqual(game.match["enemy"], name)
                self.assertEqual(game.match["player_side"], entry["side"])
                self.assertEqual(game.match["enemy_side"], entry["side"])
                self.assertEqual(game.match["difficulty"], 0)
                arsenal = game.arsenal
                self.assertIs(arsenal, game.arsenal)
                self.assertEqual(game.state["frame"], 0)
                self.assertTrue(all(u["name"] in arsenal for u in game.state["obs"]["own"]))
                self.assertFalse(any(u["targets"] for u in game.state["obs"]["own"]))
                self.assertTrue(all(u["last_shot"] == -1 for u in game.state["obs"]["own"]))
                self.assertTrue(arsenal["FV"]["gunner"])
                self.assertGreater(arsenal["HTK"]["passenger_limit"], arsenal["FV"]["passenger_limit"])
                self.assertTrue(arsenal["DEST"]["naval"])
                self.assertFalse(arsenal["HTNK"]["naval"])
                self.assertTrue(any(w["aa"] for w in arsenal["HTK"]["weapons"]))
                gun = arsenal["HTNK"]["weapons"][0]
                self.assertFalse(gun["aa"])
                self.assertGreater(gun["verses"][arsenal["MTNK"]["armor"]],
                                   gun["verses"][arsenal["E1"]["armor"]])
        with self.assertRaisesRegex(RuntimeError, "invalid --enemy"):
            with Battle(DATA, engine=EXE, enemy="Neutral"):
                self.fail("a passive house was accepted")

    def test_lock_and_command_checks(self):
        with Battle(DATA, engine=EXE) as game:
            # An oversized raw request cannot advance the game or desynchronize
            # the next SDK command. Include a valid step in the ignored suffix.
            for _ in range(4):
                self.assertEqual(game.link.proc.stdin.write(b"x" * 4096), 4096)
            game.link.proc.stdin.write(b"step 1\n")
            with self.assertRaisesRegex(RuntimeError, "request_too_large"):
                game.link.receive()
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
            for invalid in [("harvest", tank, 1), ("place_near", -1, 1), ("enter", True, truck),
                            ("cancel_ready", 1), ("disguise", tank), ("infiltrate", tank, 2**31)]:
                with self.subTest(action=invalid), self.assertRaises(ValueError):
                    game.step([("deploy", truck), invalid])
            self.assertEqual(game.state["frame"], 4)
            cases = [(("produce", "UNKNOWN"), "unknown_type"), (("place",), "not_ready"),
                     (("cancel_ready",), "not_ready"), (("enter", tank, truck), "cannot_enter"),
                     (("harvest", tank, *game.match["spawn"]), "cannot_harvest"),
                     (("stop", 999999), "invalid_unit"), (("move", tank, 2**31-1, 1), "out_of_bounds")]
            # A friendly id must not be resolved as an enemy contact.
            for action in ("attack", "capture", "disguise", "infiltrate"):
                cases.extend([((action, tank, truck), "unknown_contact"), ((action, tank, 999999), "unknown_contact")])
            cases.append((("deploy", truck), None))
            moved = game.step([action for action, _ in cases], ticks=120)
            self.assertEqual(moved["orders"], [error for _, error in cases])
            self.assertIn("NACNST", {u["name"] for u in moved["obs"]["own"]})
            self.assertIn("NAPOWR", moved["production"]["available"])

    def test_undeploy_before_moving(self):
        with Battle(DATA, engine=EXE, player="Americans") as game:
            live = game.step(ticks=12)
            uid = next(u["id"] for u in live["obs"]["own"] if u["name"] == "E1" and u["can_deploy"])
            state = game.step([("deploy", uid)], ticks=60)
            self.assertEqual(state["orders"], [None])
            self.assertTrue(next(u["deployed"] for u in state["obs"]["own"] if u["id"] == uid))
            goal = game.match["other_spawn"]
            state = game.step([("move", uid, *goal), ("attack_move", uid, *goal), ("deploy", uid)], ticks=60)
            self.assertEqual(state["orders"], ["cannot_move", "cannot_move", None])
            state = game.step([("move", uid, *goal)])
            self.assertEqual(state["orders"], [None])

    def test_placement_and_harvest(self):
        with Battle(DATA, engine=EXE) as game:
            def wait_for(label, ready):
                for _ in range(125):
                    self.assertEqual(game.state["result"], "running", label)
                    if ready(game.state):
                        return game.state
                    game.step()
                self.fail(f"Waiting for {label} at frame {game.state['frame']}")

            hidden = game.match["other_spawn"]
            home = game.match["spawn"]
            truck = next(u["id"] for u in game.step(ticks=4)["obs"]["own"] if u["kind"] == "mcv")
            self.assertEqual(game.step([("deploy", truck)], ticks=120)["orders"], [None])
            for name in ("NAPOWR", "NAHAND", "NAREFN"):
                wait_for(name, lambda s: name in s["production"]["available"])
                state = game.step([("produce", name)] * 2)
                self.assertEqual(state["orders"], [None, "order_pending"])
                ready = wait_for(name, lambda s: s["production"]["ready"] == name)
                self.assertIn("survey", ready)
                if name == "NAPOWR":
                    state = game.step([("place_near", *hidden), ("place", *hidden), ("cancel_ready",),
                                       ("place_near", *home), ("place",), ("cancel_ready",)])
                    self.assertEqual(state["orders"], ["not_visible", "invalid_site", "site_available",
                                                        None, "place_pending", "place_pending"])
                else:
                    self.assertEqual(game.step([("place",)])["orders"], [None])

            def miner(state):
                return next((u for u in state["obs"]["own"] if u["name"] == "HARV"), None)

            def can_harvest(state):
                unit = miner(state)
                return (unit and unit["controllable"] and unit["load"] < unit["capacity"]
                        and state.get("survey", {}).get("ore"))

            state = wait_for("harvester and visible ore", can_harvest)
            cells = self.visible_cells(state)
            self.assertNotIn(tuple(hidden), cells)
            unit = miner(state)
            uid = unit["id"]
            self.assertGreater(unit["capacity"], 0)
            self.assertGreaterEqual(unit["load"], 0)
            deposits = {(x, y) for x, y, _, _ in state["survey"]["ore"]}
            occupied = {(u["x"], u["y"]) for u in state["obs"]["own"]}
            ore = min(deposits - occupied, key=lambda p: ((p[0]-unit["x"])**2 + (p[1]-unit["y"])**2, p))
            clear = next(p for p, kind in cells.items() if kind == "land" and p not in deposits)
            state = game.step([("harvest", uid, *hidden), ("harvest", uid, *clear),
                               ("harvest", uid, 2**31-1, 1), ("harvest", uid, *ore)])
            self.assertEqual(state["orders"], ["not_visible", "cannot_harvest", "out_of_bounds", None])
            # Acceptance only enqueues the click. Observe the same vehicle gathering ore.
            loaded = miner(wait_for("ore in storage", lambda s: miner(s) and miner(s)["load"] > unit["load"]))
            self.assertEqual(loaded["id"], uid)
            self.assertLessEqual(loaded["load"], loaded["capacity"])

    def test_full_battle(self):
        with Battle(DATA, engine=EXE) as game:
            bot = Commander(game.match, arsenal=game.arsenal)
            seen = targeted = placed = fired = False
            previous = set()
            checked_lost = False
            shots = {}
            while game.state["result"] == "running" and game.state["frame"] < 36000:
                state = game.state
                self.assertNotIn("report", state)
                for contact in state["obs"]["contacts"]:
                    seen = True
                    self.assertEqual(set(contact), {"x", "y", "kind", "name", "id", "health", "airborne"})
                    self.assertIn(contact["health"], ("green", "yellow", "red"))
                placed |= any(o["name"] == "NAPOWR" for o in state["obs"]["own"])
                known = {e["id"] for e in state["obs"]["contacts"]}
                own = {u["id"] for u in state["obs"]["own"]}
                self.assertTrue(known.isdisjoint(own))
                self.assertLessEqual(set(state["obs"]["infiltrated"]), known)
                for u in state["obs"]["own"]:
                    self.assertGreaterEqual(u["last_shot"], shots.get(u["id"], -1))
                    self.assertLess(u["last_shot"], state["frame"])
                    self.assertGreaterEqual(u["reload"], 0)
                    self.assertGreaterEqual(u["burst_index"], 0)
                    if u["target"] is not None:
                        self.assertIn(u["target"], known)
                    shots[u["id"]] = u["last_shot"]
                    fired |= u["last_shot"] >= 0
                    self.assertIs(type(u["ammo"]), int)
                    for flag in ("elite", "veteran", "deployed", "can_deploy"):
                        self.assertIs(type(u[flag]), bool)
                    if not u["controllable"]:
                        self.assertFalse(u["targets"])
                    for field in ("captures", "disguises", "infiltrates"):
                        self.assertLessEqual(set(u.get(field, ())), known)
                    if u["kind"] == "infantry":
                        self.assertLessEqual(set(u["transports"]), own)
                    if "passengers" in u:
                        self.assertTrue(own.isdisjoint(u["passengers"]))
                    if not u["targets"]:
                        continue
                    targeted = True
                    rules = game.arsenal[u["name"]]
                    slots = {w["slot"] for w in rules["weapons"]}
                    if u["elite"]:
                        slots.update(w["slot"] for w in rules["elite_weapons"])
                    for contact, slot in u["targets"]:
                        self.assertIn(contact, known)
                        self.assertIn(slot, slots, u["name"])
                actions = bot.decide(state)
                expected = [None] * len(actions)
                lost = previous - known
                if lost and not checked_lost and len(actions) < 64 and not state["obs"]["input_locked"]:
                    shooter = next((u for u in state["obs"]["own"] if u["controllable"] and u["armed"]), None)
                    if shooter:
                        actions.insert(0, ("attack", shooter["id"], min(lost)))
                        expected.insert(0, "unknown_contact")
                        checked_lost = True
                previous = known
                self.assertEqual(game.step(actions)["orders"], expected, actions)
            self.assertTrue(seen and targeted and placed and fired)
            self.assertIn(game.state["result"], ("victory", "defeat"))
            self.assertNotIn("obs", game.state)
            self.assertNotIn("survey", game.state)
            report = game.state["report"]
            self.assertGreaterEqual(report["ai_enabled_frame"], 0)
            self.assertGreater(report["ai_peak_buildings"], 1)
            self.assertGreater(report["computer"]["built"], 0)
            self.assertGreaterEqual(game.state["frame"], report["elimination_frame"])
            self.assertTrue(report["computer" if game.state["result"] == "victory" else "player"]["defeated"])
            with self.assertRaises(RuntimeError):
                game.step([])
            with self.assertRaises(RuntimeError):
                game.survey()
            with self.assertRaises(RuntimeError):
                _ = game.arsenal


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", default=ENGINE, type=Path)
    parser.add_argument("--bootstrap", type=Path)
    parser.add_argument("--game-dir", type=Path)
    args, rest = parser.parse_known_args()
    if args.engine is None:
        parser.error("Pass --engine pointing to the native executable or RA2.app")
    EXE, DATA = args.engine.resolve(), args.game_dir
    BOOTSTRAP = args.bootstrap.resolve() if args.bootstrap else None
    unittest.main(argv=[sys.argv[0], *rest])
