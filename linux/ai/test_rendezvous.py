# SPDX-License-Identifier: GPL-3.0-or-later
"""Opening rendezvous, fallback orders and isolated SDK play."""
from copy import deepcopy
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from linux.ai.skirmish import Commander, play  # noqa: E402
from linux.ai.skirmish.game import encode  # noqa: E402
from linux.ai.skirmish.rendezvous import Rendezvous  # noqa: E402


MATCH = dict(spawn=[20, 40], other_spawn=[80, 20], player_side="ThirdSide")
GUN = dict(slot=0, damage=60, burst=1, rof=50, range=6, min_range=0, ag=True, aa=False,
           never_use=False, verses=[1], mind_control=False, psychic_damage=False)
RULES = {name: dict(armor=0, weapons=[GUN], elite_weapons=[], air_range_bonus=0, hp=300)
         for name in ("LTNK", "INIT", "HTNK", "SMIN", "YURI", "MTNK")}
LAND = [[31, 42, 48, "land"]]


def unit(i, x, y, name="LTNK", **extra):
    return dict(id=i, name=name, x=x, y=y, kind="infantry" if name in ("INIT", "YURI") else "vehicle",
                hp=300, mission=2, controllable=True, armed=True, elite=False, targets=[],
                deployed=False, can_deploy=False, controlled=0) | extra


def army():
    return ([unit(i, 18+i, 40) for i in range(1, 6)]
            + [unit(6, 70, 20, "INIT"), unit(7, 43, 31, "INIT"),
               unit(8, 45, 31, "INIT"), unit(9, 44, 31, "INIT")])


def state(frame, own, runs=None, *, enemies=(), orders=()):
    obs = dict(own=own, contacts=list(enemies), input_locked=frame == 0, money=2000)
    factory = dict(available=[], ready=None, busy=dict(building=None, unit=None, infantry=None))
    result = dict(frame=frame, obs=obs, orders=list(orders), production=factory)
    if runs is not None:
        result["survey"] = dict(runs=runs, ore=[], sites={})
    return result


def start(cls=Rendezvous, match=MATCH, **options):
    bot = cls(match, arsenal=RULES, **options)
    bot.decide(state(0, army()))
    return bot


def tank_moves(actions):
    return [a for a in actions if a[0] == "move" and a[1] in range(1, 6)]


class Tests(unittest.TestCase):
    @patch("linux.ai.skirmish.runner.Battle")
    def test_sdk_play(self, battle):
        game = battle.return_value.__enter__.return_value
        game.match, game.arsenal = MATCH, RULES
        game.state = state(0, army()) | dict(result="running")
        game.step.side_effect = [state(f, army(), LAND) | dict(result="running") for f in (1320, 1332)]
        result = play(".", policy=Rendezvous, player="YuriCountry", ticks=1320, limit=1332)
        self.assertEqual(result["result"], "timeout")
        self.assertEqual(tank_moves(game.step.call_args.args[0]), [("move", i, 45, 31) for i in range(1, 6)])

    def test_first_wave_only(self):
        own = army() + [unit(20, 20, 40), unit(21, 50, 30, "SMIN"), unit(22, 45, 31, "YURI", controlled=1)]
        own.extend(unit(i, 70, 20, "INIT") for i in range(23, 29))
        bot, control = start(), start(Commander)
        early = state(1308, own, LAND)
        self.assertEqual(bot.decide(early), control.decide(early))
        st = state(1320, own)  # no new survey, use the previous observation
        copy = deepcopy(st)
        actual, base = bot.decide(st), control.decide(st)
        self.assertEqual(st, copy)
        self.assertEqual(tank_moves(actual), [("move", i, 45, 31) for i in range(1, 6)])
        moves = [a[1] for a in actual if a[0] == "move"]
        self.assertEqual(len(moves), len(set(moves)))
        self.assertEqual([a for a in actual if a[1] > 5], [a for a in base if a[1] > 5])
        self.assertIn(("move", 20, 80, 20), actual)
        self.assertEqual(bot.previous, actual)
        for a in actual:
            encode(a)
        self.assertFalse(tank_moves(bot.decide(state(1332, own, orders=[None]*len(actual)))))

    def test_arrival_timeout_and_no_chasing(self):
        bot, own = start(), army()
        bot.decide(state(1320, own, LAND))
        own[0].update(x=42, y=31)
        own[7].update(x=62, y=24)
        self.assertEqual(tank_moves(bot.decide(state(1332, own))), [("move", 1, 80, 20)])
        own[0].update(x=60)
        expected = [("move", 1, 80, 20)] + [("move", i, 45, 31) for i in range(2, 6)]
        self.assertEqual(tank_moves(bot.decide(state(1512, own))), expected)
        self.assertEqual(tank_moves(bot.decide(state(1740, own))), [("move", i, 80, 20) for i in range(1, 6)])

    def test_early_combat_releases_only_that_tank(self):
        bot, troops = start(), army()
        troops[0]["targets"] = [[71, 0]]
        target = dict(id=71, name="HTNK", x=22, y=39, health="green", airborne=False, kind="vehicle")
        first = bot.decide(state(1308, troops, LAND, enemies=[target]))
        self.assertIn(("attack", 1, 71), first)
        troops[0].update(targets=[], mission=5)
        actions = bot.decide(state(1320, troops, orders=[None] * len(first)))
        self.assertIn(("move", 1, 80, 20), actions)
        self.assertIn(("move", 2, 45, 31), actions)

    def test_visible_attack_wins(self):
        bot, own = start(), army()
        bot.decide(state(1320, own, LAND))
        own[0]["targets"] = [[71, 0]]
        enemy = dict(id=71, name="HTNK", x=22, y=39, health="green", airborne=False, kind="vehicle")
        actions = bot.decide(state(1332, own, enemies=[enemy]))
        self.assertEqual([a for a in actions if a[1] == 1], [("attack", 1, 71)])
        own[0]["targets"] = []
        self.assertIn(("move", 1, 80, 20), bot.decide(state(1344, own)))

    def test_terrain_and_rejection(self):
        bot, own = start(), army()
        runs = [[31, 44, 45, "water"], [31, 46, 46, "blocked"], [32, 45, 46, "land"]]
        actions = bot.decide(state(1320, own, runs))
        self.assertEqual(tank_moves(actions), [("move", i, 45, 32) for i in range(1, 6)])
        errors = ["cannot_move" if a[1] == 2 else None for a in actions]
        actions = bot.decide(state(1332, own, orders=errors))
        self.assertEqual(tank_moves(actions), [("move", i, 46, 32) for i in range(1, 6)])
        errors = ["out_of_bounds" if a[1] == 1 else None for a in actions]
        actions = bot.decide(state(1344, own, orders=errors))
        self.assertEqual(tank_moves(actions), [("move", i, 80, 20) for i in range(1, 6)])

    def test_fallback(self):
        for runs in (None, [], [[31, 5, 33, "land"]], [[31, 40, 60, "bridge"]]):
            st = state(1320, army(), runs)
            self.assertEqual(start().decide(st), start(Commander).decide(st))
        st = state(1320, army()[:5], LAND)
        self.assertEqual(start().decide(st), start(Commander).decide(st))

    def test_recheck_survey(self):
        bot, own = start(), army()
        bot.decide(state(1320, own, LAND))
        # A new survey changes the only available cell. The next correction
        # must still be near the original infantry, never a drifting target.
        self.assertEqual(tank_moves(bot.decide(state(1332, own, [[31, 51, 51, "land"]]))),
                         [("move", i, 51, 31) for i in range(1, 6)])
        self.assertEqual(tank_moves(bot.decide(state(1344, own, [[31, 52, 52, "land"]]))),
                         [("move", i, 80, 20) for i in range(1, 6)])

    def test_any_opponent(self):
        for side in ("GDI", "Nod", "ThirdSide"):
            bot = start(match=MATCH | dict(enemy_side=side))
            self.assertEqual(tank_moves(bot.decide(state(1320, army(), LAND))),
                             [("move", i, 45, 31) for i in range(1, 6)])

    def test_switch_and_other_factions(self):
        for side in ("ThirdSide", "GDI", "Nod"):
            match = MATCH | dict(player_side=side)
            enabled = side != "ThirdSide"
            st = state(1320, army(), LAND)
            bot = start(match=match, enabled=enabled)
            self.assertEqual(bot.decide(st), start(Commander, match).decide(st))


if __name__ == "__main__":
    unittest.main()
