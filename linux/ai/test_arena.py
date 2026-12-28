# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the compiled bot through its Python interface (standard library only)."""
import io
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from linux.ai import Arena, Duel
from linux.ai.demo import match, self_play
from linux.ai.replay import collect

EXE = None


class ArenaTests(unittest.TestCase):
    def open(self, **kwargs):
        arena = Arena(exe=EXE, **kwargs)
        self.addCleanup(arena.close)
        return arena

    def test_private_by_default(self):
        env = self.open(max_frames=10)
        with self.assertRaisesRegex(RuntimeError, "reset_required"):
            env.observe()
        initial, _ = env.reset()
        self.assertEqual(initial["frame"], 0)
        self.assertFalse(initial["contacts"])
        with self.assertRaises(PermissionError):
            env.world()
        with self.assertRaisesRegex(RuntimeError, "labels_disabled"):
            env._request("world terrain")
        for commands in ([("order", "barracks\nworld")], [("place", 2**32, 1)],
                         [("move", 1, 2, True)], [("stop", 1)] * 65):
            with self.assertRaises(ValueError):
                env.step(commands)
        self.assertEqual(env.observe(), initial)
        unit = initial["own"][1]["uid"]
        obs, reward, ended, limit, info = env.step([
            ("move", unit, 2**31 - 1, 2), ("guard", 2**31 - 1), ("attack", unit, 123),
            ("move", unit, 36, 38), ("stop", unit), ("guard", unit)], ticks=500)
        self.assertEqual([x["error"] for x in info["orders"]],
                         ["out_of_bounds", "invalid_unit", "unknown_contact", None, None, None])
        self.assertEqual((obs["frame"], reward, ended, limit, info["result"]),
                         (10, 0, False, True, "time_limit"))
        with self.assertRaises(RuntimeError):
            env.step()
        self.assertNotEqual(env.reset(seed=7)[0]["own"], initial["own"])
        self.assertEqual(env.reset()[0], initial)

    def test_build_and_queue(self):
        env = self.open()
        env.reset()
        env.step([("deploy",)], ticks=20)
        obs = env.step([("order", "barracks")], ticks=56)[0]
        self.assertEqual(obs["production"]["ready"], "barracks")
        info = env.step([("place", 36, 38), ("place", 20, 20), ("place", 20, 20)], ticks=4)[4]
        self.assertEqual([x["error"] for x in info["orders"]], ["not_visible", None, "placement_pending"])
        obs, _, _, _, info = env.step([("order", "infantry")] * 7, ticks=4)
        self.assertEqual(obs["production"]["offers"]["infantry"]["count"], 6)
        self.assertEqual([x["error"] for x in info["orders"]], [None] * 6 + ["cannot_order"])
        obs = env.step([("suspend", "infantry")], ticks=2)[0]
        self.assertEqual(obs["production"]["offers"]["infantry"]["phase"], "paused")
        obs = env.step([("order", "infantry")], ticks=4)[0]
        self.assertEqual(obs["production"]["offers"]["infantry"]["phase"], "working")
        obs = env.step([("cancel", "infantry")], ticks=4)[0]
        self.assertEqual(obs["production"]["offers"]["infantry"]["count"], 5)

    def check_map(self, env, obs):
        world = env.world(terrain=True)
        geo, mask = env.geometry, obs["sight"]
        self.assertEqual((len(mask), len(geo["cells"]), len(geo["playable"])), (1728,) * 3)
        self.assertEqual(mask.count("."), 36)
        self.assertEqual(len(world["terrain"]), 1692)
        self.assertEqual(obs["terrain"], [p for p in world["terrain"] if mask[p[0]] in "12"])
        self.assertEqual(obs["ore"], [p for p in world["ore"] if mask[p[0]] == "2"])
        self.assertEqual(sorted((c["x"], c["y"]) for c in obs["contacts"]),
                         sorted((o["x"], o["y"]) for o in world["objects"] if o["contact"]))
        for c in obs["contacts"]:
            self.assertEqual(set(c), {"uid", "x", "y"})
            self.assertEqual(mask[geo["cells"].index([c["x"], c["y"]])], "2")
        self.assertEqual(obs["frame"], world["frame"])
        self.assertEqual(obs["credits"], world["money"][world["seat"]])

    def test_mining(self):
        env = self.open(labels=True)
        obs, _ = env.reset()
        self.check_map(env, obs)
        ore = sum(cell[2] for cell in env.world()["ore"])
        env.step([("deploy",)], ticks=20)
        env.step([("order", "refinery")], ticks=160)
        placed = env.step([("place", 20, 20)], ticks=12)[0]
        obs, _, _, _, info = env.step([("harvest",)], ticks=408)
        self.assertTrue(info["orders"][0]["queued"])
        self.assertLess(sum(cell[2] for cell in env.world()["ore"]), ore)
        self.assertGreater(obs["credits"], placed["credits"])
        self.check_map(env, obs)

    def test_fog_orders_and_sampling(self):
        env = self.open(labels=True)

        def reach_contact():
            env.reset()
            for ticks, actions in [(4, []), (51, [("deploy",)]), (55, [("order", "barracks")]),
                                   (95, [("place", 16, 21)]), (151, [("order", "infantry")])]:
                obs = env.step(actions, ticks=ticks)[0]
            send = [("attack_move", u["uid"], 36, 38) for u in obs["own"] if u["can_command"]]
            before = env.step(send, ticks=166)[0]
            self.assertEqual((before["frame"], before["contacts"]), (522, []))
            return env.step(ticks=1)[0]

        first = reach_contact()
        self.check_map(env, first)
        self.assertEqual(len(first["contacts"]), 1)
        target = first["contacts"][0]
        self.assertEqual((target["x"], target["y"]), (29, 33))
        unit = next(u["uid"] for u in first["own"] if u["kind"] == "vehicle")
        info = env.step([("stop", target["uid"]), ("attack", unit, target["uid"])], ticks=1)[4]
        self.assertEqual([x["error"] for x in info["orders"]], ["invalid_unit", None])
        self.assertEqual(reach_contact(), first)

        # An enemy soldier leaves sight at 711, stays alive, then comes back.
        visible = env.step(ticks=710 - 523)[0]
        self.check_map(env, visible)
        soldier = next(u["id"] for u in env.world()["objects"]
                       if u["contact"] and u["kind"] == "infantry" and (u["x"], u["y"]) == (34, 36))
        hidden = env.step(ticks=1)[0]
        old, = {c["uid"] for c in visible["contacts"]} - {c["uid"] for c in hidden["contacts"]}
        self.assertTrue(any(u["id"] == soldier and not u["contact"] for u in env.world()["objects"]))
        restored = env.step(ticks=89)[0]
        self.check_map(env, restored)
        self.assertTrue(any(u["id"] == soldier and u["contact"] for u in env.world()["objects"]))
        self.assertNotIn(old, [c["uid"] for c in restored["contacts"]])
        info = env.step([("attack", unit, old)], ticks=1)[4]
        self.assertEqual(info["orders"][0]["error"], "unknown_contact")
        # Batch the entire interval so this client never samples the loss of sight.
        reach_contact()
        self.assertEqual(env.step(ticks=800 - 523)[0], restored)

    def test_no_spectator_leak(self):
        env = self.open(max_frames=1240)
        initial, _ = env.reset()
        obs, reward, ended, limit, info = env.step([("deploy",)], ticks=1400)
        self.assertEqual((info["result"], reward, ended, limit), ("defeat", -1, True, False))
        self.assertTrue(obs["defeated"])
        self.assertEqual(obs["frame"], 1238)
        self.assertFalse(obs["contacts"] or obs["terrain"] or obs["ore"] or obs["own"])
        self.assertEqual(set(obs["sight"]), {".", "0"})
        self.assertEqual(obs, env.observe())
        self.assertEqual(env.reset()[0], initial)

    def test_play_and_record(self):
        plain, labelled, labels = io.StringIO(), io.StringIO(), io.StringIO()
        a = match(self.open(), 12345, plain)
        b = match(self.open(labels=True), 12345, labelled, labels)
        self.assertEqual(a, b)
        self.assertEqual((a["result"], a["reward"], a["errors"]), ("victory", 1, {}))
        self.assertEqual(plain.getvalue(), labelled.getvalue())
        rows = list(map(json.loads, plain.getvalue().splitlines()[1:]))
        truth = list(map(json.loads, labels.getvalue().splitlines()))
        self.assertEqual(len(rows), a["decisions"] + 1)
        self.assertEqual([r["obs"]["frame"] for r in rows], [r["state"]["frame"] for r in truth])
        self.assertNotIn("objects", rows[-1]["obs"])
        with TemporaryDirectory() as tmp:
            player = Path(tmp) / "player.jsonl"
            label = Path(tmp) / "labels.jsonl"
            player.write_text(plain.getvalue())
            label.write_text(labels.getvalue())
            self.assertEqual(collect(player, label)["game"], "vs_ai")
            truth[0]["seed"] += 1
            label.write_text("\n".join(map(json.dumps, truth)))
            with self.assertRaisesRegex(ValueError, "Different games"):
                collect(player, label)

    def test_duel_seats(self):
        with Duel(exe=EXE, labels=True, max_frames=200) as env:
            players, _ = env.reset(seed=7)
            left, right = players
            self.assertNotEqual(left["sight"], right["sight"])
            self.assertFalse(left["contacts"] or right["contacts"])
            self.assertEqual(left["credits"], right["credits"])
            self.assertEqual(env.world(seat=1)["seat"], 1)
            # A syntax error on blue must not submit red's commands either.
            with self.assertRaises(ValueError):
                env.step([("deploy",)], [("stop", False)])
            self.assertEqual(env.observe(), players)
            env.step([("deploy",)], [("deploy",)], ticks=20)
            env.step([("order", "barracks")], ticks=56)
            env.step([("place", 20, 20)], ticks=4)
            obs, rewards, done, limit, info = env.step([("order", "infantry")], ticks=150)
            self.assertEqual((rewards, done, limit), ((0.0, 0.0), False, True))
            self.assertEqual([i["result"] for i in info], ["time_limit"] * 2)
            self.assertEqual(obs[0]["production"]["offers"]["infantry"]["deployed"], 3)
            self.assertEqual(obs[1]["production"]["offers"]["infantry"]["deployed"], 2)
            self.assertEqual(obs[1]["credits"], 5000)
            # Both engines saw the sidebar place the new soldier before 200.
            def common(seat):
                w = env.world(seat=seat)
                for obj in w["objects"]:
                    del obj["contact"]
                return w["money"], w["objects"], w["ore"]
            self.assertEqual(common(0), common(1))
            self.assertEqual(env.reset(seed=7)[0], players)

    def test_self_play(self):
        with Duel(exe=EXE) as env:
            red, blue = self_play(env, 12345)
            self.assertEqual({red["result"], blue["result"]}, {"victory", "defeat"})
            self.assertEqual(red["frame"], blue["frame"])
            self.assertEqual(red["reward"], -blue["reward"])
            self.assertFalse(red["errors"] or blue["errors"])
            lost = env.observe()[0 if red["reward"] < 0 else 1]
            self.assertTrue(lost["defeated"])
            self.assertFalse(lost["terrain"] or lost["contacts"])
            with self.assertRaises(PermissionError):
                env.world(seat=1)

    def test_duel_disconnect(self):
        with Duel(exe=EXE, labels=True) as env:
            env.reset()
            procs = [w._proc for w in env._workers]
            dirs = [Path(w._tmp.name) for w in env._workers]
            procs[1].terminate()
            procs[1].wait(timeout=5)
            with self.assertRaises(BrokenPipeError):
                env.world(seat=1)
            self.assertTrue(all(p.poll() is not None for p in procs))
            self.assertFalse(any(p.exists() for p in dirs))


if __name__ == "__main__":
    if len(sys.argv) > 1 and not sys.argv[1].startswith("-"):
        EXE = Path(sys.argv.pop(1))
    unittest.main()
