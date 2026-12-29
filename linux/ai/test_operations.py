# SPDX-License-Identifier: GPL-3.0-or-later
"""Specialists and per-unit control, using only the information a player has."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from linux.ai.skirmish import play  # noqa: E402
from linux.ai.skirmish.maneuvers import Maneuvers  # noqa: E402
from linux.ai.skirmish.operations import Operations, intercepts  # noqa: E402


def entry(uid, name, x, **extra):
    return dict(id=uid, name=name, kind="building", x=x, y=20, controllable=True, mission=5) | extra


class OperationsTests(unittest.TestCase):
    def setUp(self):
        self.home = dict(x=1, y=20)
        self.goal = (35, 20)
        self.rules = {n: dict(detect_disguise=n == "DOG", detect_range=0, sight=6, hp=200)
                      for n in ("FV", "DOG", "E1", "GAREFN", "GAPILE", "GAPOWR", "GAWEAP", "GATECH", "NASAM")}
        self.bot = Operations(self.rules, self.home, self.goal, transport=True)
        self.engineer = entry(1, "ENGINEER", 3, captures=[], transports=[2])
        self.car = entry(2, "FV", 4, passengers=[], moving=False, can_deploy=False, hp=200)
        self.spy = entry(5, "SPY", 2, disguise="E1", disguises=[], infiltrates=[8])
        self.training = dict(vehicles=False, infantry=False, allied=False, soviet=False, yuri=False)
        self.contacts = {8: entry(8, "GAREFN", 34)}

    def orders(self, frame, own, cash=0, survey=None):
        state = dict(frame=frame, obs=dict(own=own, training=self.training, money=cash))
        if survey is not None:
            state["survey"] = survey
        return self.bot.orders(state, self.contacts)

    def test_never_drive_before_boarding_and_release_after_unloading(self):
        self.assertEqual(self.orders(900, [self.engineer]), ([], {1}))
        team = [self.engineer, self.car]
        self.assertEqual(self.orders(1300, team), ([("enter", 1, 2)], {1, 2}))
        self.assertEqual(self.orders(1372, team), ([], {1, 2}))
        bus = self.car | dict(passengers=[1], can_deploy=True)
        self.assertEqual(self.orders(1456, [bus]), ([("move", 2, 34, 20)], {1, 2}))
        self.assertEqual(self.orders(1650, [bus | dict(x=32)]), ([("deploy", 2)], {1, 2}))
        self.assertEqual(self.orders(1662, [bus | dict(x=32, mission=16)]), ([], {1, 2}))
        self.assertEqual(self.orders(1698, team), ([], set()))
        self.assertFalse(self.bot.transport)

    def test_lost_transport_cannot_hold_back_an_engineer(self):
        self.orders(1300, [self.engineer, self.car])
        self.assertEqual(self.orders(1312, [self.engineer]), ([], set()))
        self.assertFalse(self.bot.transport)

    def test_stalled_engineer_retries_elsewhere_without_abandoning_a_live_capture(self):
        self.contacts[9] = entry(9, "GAPILE", 26)
        unit = self.engineer | {"captures": [8, 9]}
        self.bot.approach_order(1000, unit, self.contacts[8])
        self.assertEqual(len(self.bot.options(1200, unit | dict(mission=8), self.contacts)), 2)
        self.assertEqual(self.bot.options(1212, unit, self.contacts), [self.contacts[9]])
        self.assertEqual(len(self.bot.options(1944, unit, self.contacts)), 2)

    def test_disguise_before_infiltration(self):
        self.contacts.update({9: entry(9, "E1", 20), 10: entry(10, "DOG", 10, y=35)})
        fresh = self.spy | dict(disguise=None, disguises=[9, 10])
        self.assertEqual(self.orders(4000, [fresh])[0], [("disguise", 5, 9)])
        self.assertFalse(self.orders(4012, [fresh])[0])
        self.assertEqual(self.orders(4048, [self.spy])[0], [("infiltrate", 5, 8)])
        self.assertFalse(self.orders(4060, [self.spy])[0])

    def test_detector_detour_needs_explored_land_and_changes_after_rejection(self):
        guard = self.contacts[10] = entry(10, "DOG", 18)
        self.assertEqual(self.orders(4000, [self.spy])[0], [])
        survey = dict(runs=[[y, 1, 35, "land"] for y in range(3, 38)])
        orders = self.orders(4012, [self.spy], survey=survey)[0]
        self.assertEqual(self.bot.screen, {10})
        op, uid, x, y = orders[0]
        self.assertEqual((op, uid), ("move", self.spy["id"]))
        via = dict(x=x, y=y)
        self.assertFalse(intercepts(self.spy, via, guard, 6))
        self.assertFalse(intercepts(via, self.contacts[8], guard, 6))
        self.bot.feedback(orders, ["cannot_move"])
        alternative = self.orders(4024, [self.spy])[0][0]
        self.assertEqual(alternative[0], "move")
        self.assertNotEqual(alternative[2:], (x, y))
        del self.contacts[10]
        self.assertEqual(self.orders(4036, [self.spy])[0], [("infiltrate", 5, 8)])
        self.assertFalse(self.bot.screen)

    def test_disengage_when_a_guard_arrives(self):
        self.assertTrue(self.orders(3000, [self.spy])[0])
        self.contacts[10] = entry(10, "DOG", 33)
        self.assertEqual(self.orders(3012, [self.spy])[0], [("stop", 5)])
        self.assertEqual(self.orders(3024, [self.spy | dict(x=30)])[0], [("move", 5, 1, 20)])

    def test_weigh_funds_power_and_tech_already_obtained(self):
        self.contacts.update({i: entry(i, n, 34) for i, n in enumerate(
            ("GAPOWR", "GAWEAP", "GATECH", "GAPILE", "NASAM"), 9)})
        def choose(uid, cash):
            spy = self.spy | dict(id=uid, infiltrates=[8, 9, 10, 11, 12])
            return self.orders(5000, [spy], cash)[0][0][-1]
        self.assertEqual(choose(1, 100), 8)
        self.assertEqual(choose(2, 3000), 9)
        self.bot.raided.update({8, 9})
        self.assertEqual(choose(3, 3000), 10)
        self.training["vehicles"] = True
        self.assertEqual(choose(4, 3000), 11)
        self.training["allied"] = True
        self.assertEqual(choose(5, 3000), 12)

    def test_wait_for_burst_and_ally_cover_before_pulling_back(self):
        moves = Maneuvers(self.home, self.goal, False)
        unit = entry(1, "HTNK", 26, kind="vehicle", hp=30, last_shot=800, reload=38, burst_index=0)
        wing = entry(2, "HTNK", 28)
        enemy = entry(8, "MTNK", 30, kind="vehicle")
        attack = ("attack", 1, 8)
        def order(frame, u, squad):
            return moves.adjust(frame, u, attack, {8: enemy}, squad, {"HTNK": dict(hp=200)})
        team = [unit, wing]
        self.assertEqual(order(804, unit | dict(last_shot=-1), team), attack)
        self.assertEqual(order(804, unit | dict(burst_index=1), team), attack)
        self.assertEqual(order(804, unit | dict(reload=11), team), attack)
        self.assertEqual(order(804, unit, [unit]), attack)
        self.assertEqual(order(804, unit, team), ("move", 1, 1, 20))
        self.assertIsNone(order(828, unit, team))
        self.assertEqual(order(840, unit, team), attack)

    def test_only_one_of_three_uses_an_intermediate_waypoint(self):
        moves = Maneuvers(self.home, self.goal, True)
        units = [entry(i, "E2", 2, kind="infantry") for i in range(1, 4)]
        flank = [moves.flank_order(0, u) for u in units]
        self.assertIsNone(flank[0])
        self.assertNotEqual(flank[1][2:], self.goal)
        self.assertIsNone(flank[2])
        self.assertEqual(moves.flank_order(12, units[1]), flank[1])
        self.assertIsNone(moves.flank_order(1700, units[1]))

    def test_strategy_validation_precedes_launch(self):
        with self.assertRaises(ValueError):
            play(".", strategy="unknown")
        with self.assertRaises(ValueError):
            play(".", strategy="combined", policy=object)


if __name__ == "__main__":
    unittest.main()
