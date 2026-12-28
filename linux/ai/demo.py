# SPDX-License-Identifier: GPL-3.0-or-later
"""Play the two-seat ground trial using only the player's observation."""
import argparse
from collections import Counter
from contextlib import ExitStack
import json
from pathlib import Path

from .ra2_env import Arena, Duel


class Commander:
    """A scripted opponent for the built-in practice board, not a trained model."""
    def __init__(self, obs, geometry):
        start = next(u for u in obs["own"] if u["kind"] == "mcv")
        x, y = start["x"], start["y"]
        axes = zip(*(p for p in geometry["cells"] if p))
        self.cx, self.cy = ((min(v) + max(v)) // 2 for v in axes)
        self.forward = 1 if x < self.cx else -1
        self.opening = [
            ([("deploy",)], 20),
            ([("order", "barracks")], 56),
            ([("place", x + 3*self.forward, y + self.forward)], 4),
            ([("order", "workshop")] + [("order", "infantry")] * 6, 112),
            ([("place", x+1, y-3)], 4),
        ]
        self.next_vehicle = 0
        self.last = {}

    def decide(self, obs):
        if self.opening:
            return self.opening.pop(0)
        frame, ticks = obs["frame"], 24
        actions = []
        offers = obs["production"]["offers"]
        car, soldier = offers["vehicle"], offers["infantry"]
        # Reserve some money for unfinished orders. Keep the vehicle exit free.
        budget = obs["credits"] - sum(q["count"] * q["cost"] for q in (car, soldier))
        if frame >= self.next_vehicle and car["phase"] == "available" and budget >= car["cost"]:
            actions.append(("order", "vehicle"))
            self.next_vehicle = frame + 180
            budget -= car["cost"]
        if soldier["phase"] in ("working", "available") and budget >= soldier["cost"]:
            n = min(4 - soldier["count"], budget // soldier["cost"])
            actions.extend([("order", "infantry")] * n)

        foe = min(obs["contacts"], key=lambda c: c["uid"], default=None)
        for unit in obs["own"]:
            kind, uid = unit["kind"], unit["uid"]
            if kind not in ("vehicle", "infantry") or not unit["can_command"]:
                continue
            # Rally, send the slower infantry first, then focus one visible contact.
            if frame < (800 if kind == "vehicle" else 680):
                offset = uid % 3 - 1
                order = ("attack_move", uid, self.cx - 4*self.forward + offset,
                         self.cy - 4*self.forward - offset)
            elif foe:
                order = ("attack", uid, foe["uid"])
            else:
                order = ("attack_move", uid, self.cx + 9*self.forward, self.cy + 9*self.forward)
            if order != self.last.get(uid) or (unit["mission"] == 5 and frame % 120 < ticks):
                actions.append(order)
        return actions, ticks

    def acknowledge(self, actions, receipts):
        for action, receipt in zip(actions, receipts):
            if receipt["queued"] and action[0] in ("attack", "attack_move"):
                self.last[action[1]] = action


def _play(env, seed, streams):
    """One player record and optionally one privileged record per local side."""
    paired = isinstance(env, Duel)
    obs, _ = env.reset(seed=seed)
    if not paired:
        obs = (obs,)
    bots = [Commander(o, env.geometry) for o in obs]
    stats = [dict(seed=seed, first_contact=None, queued=0, errors=Counter()) for _ in bots]
    mode = "self_play" if paired else "vs_ai"
    for side, (player, _) in enumerate(streams):
        if player:
            print(json.dumps(dict(seed=seed, mode=mode, seat=side, geometry=env.geometry)), file=player)

    def snapshot(obs, decision):
        for side, (o, (_, labels)) in enumerate(zip(obs, streams)):
            if o["contacts"] and stats[side]["first_contact"] is None:
                stats[side]["first_contact"] = o["frame"]
            if labels:
                world = env.world(seat=side, terrain=not decision) if paired else env.world(terrain=not decision)
                row = dict(decision=decision, state=world)
                if not decision:
                    row.update(seed=seed, mode=mode)
                print(json.dumps(row), file=labels)

    decision = 0
    snapshot(obs, decision)
    while True:
        # Identical decision schedules, independent observations and orders.
        plans = [bot.decide(o) for bot, o in zip(bots, obs)]
        actions, intervals = zip(*plans)
        ticks = intervals[0]
        if len(set(intervals)) != 1:
            raise RuntimeError("The example commanders must use the same decision schedule")
        new_obs, rewards, terminated, truncated, infos = env.step(*actions, ticks=ticks)
        if not paired:
            new_obs, rewards, infos = (new_obs,), (rewards,), (infos,)
        for side, bot in enumerate(bots):
            orders = infos[side]["orders"]
            bot.acknowledge(actions[side], orders)
            for receipt in orders:
                if receipt["queued"]:
                    stats[side]["queued"] += 1
                else:
                    stats[side]["errors"][receipt["error"]] += 1
            record, _ = streams[side]
            if record:
                print(json.dumps(dict(decision=decision, obs=obs[side], actions=actions[side], ticks=ticks,
                                      reward=rewards[side], terminated=terminated, truncated=truncated,
                                      info=infos[side])), file=record)
        obs = new_obs
        decision += 1
        snapshot(obs, decision)
        if terminated or truncated:
            for side, ((record, _), o) in enumerate(zip(streams, obs)):
                if record:
                    print(json.dumps(dict(decision=decision, obs=o)), file=record)
                stats[side].update(frame=o["frame"], result=infos[side]["result"], reward=rewards[side],
                                   terminated=terminated, truncated=truncated, decisions=decision)
            return stats


def match(env, seed, record=None, labels=None):
    """Play against the built-in AI. Both streams include the final observation."""
    return _play(env, seed, [(record, labels)])[0]


def self_play(env, seed, red=(None, None), blue=(None, None)):
    """Play two scripted commanders. Return summaries in red, blue order."""
    return _play(env, seed, [red, blue])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--seeds", type=int, nargs="+", default=[12345])
    parser.add_argument("--record", type=Path, help="New folder for JSONL player trajectories")
    parser.add_argument("--labels", action="store_true", help="Also save separate privileged states")
    parser.add_argument("--self-play", action="store_true", help="Run both sides using the example script")
    parser.add_argument("--exe", type=Path, help="Override the path to ra2_bootstrap_test")
    args = parser.parse_args()
    if args.labels and not args.record:
        parser.error("--labels requires --record")
    if any(s < 0 or s >= 2**31 for s in args.seeds):
        parser.error("Seeds must be between 0 and 2147483647")
    if args.record:
        if len(set(args.seeds)) != len(args.seeds):
            parser.error("Use distinct seeds for recording")
        args.record.mkdir(parents=True, exist_ok=False)
    engine = Duel if args.self_play else Arena
    with engine(exe=args.exe, labels=args.labels) as env:
        for seed in args.seeds:
            with ExitStack() as stack:
                def streams(suffix):
                    if not args.record:
                        return None, None

                    def stream(kind):
                        path = args.record / f"{kind}-{seed}{suffix}.jsonl"
                        return stack.enter_context(path.open("x", encoding="utf-8"))
                    return stream("player"), stream("labels") if args.labels else None

                if args.self_play:
                    red, blue = self_play(env, seed, streams("-red"), streams("-blue"))
                    result = dict(red=red, blue=blue)
                else:
                    result = match(env, seed, *streams(""))
                print(json.dumps(result), flush=True)


if __name__ == "__main__":
    main()
