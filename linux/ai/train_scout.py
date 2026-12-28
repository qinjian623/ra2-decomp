# SPDX-License-Identifier: GPL-3.0-or-later
"""Train a tiny tabular scout and compare it with random and fixed directions."""
import argparse
import json
from pathlib import Path
from random import Random
from statistics import mean

from .scout import ScoutEnv


ALPHA = 0.2
GAMMA = 0.93
BINS = 10


def key(obs):
    # Keep the model intentionally small. The policy has no enemy coordinates.
    x, y = obs["position"]
    return f"{x // BINS},{y // BINS}"


def best(values):
    return max(range(len(values)), key=values.__getitem__)


def episode(env, seed, policy, table, rng, epsilon=0.0):
    obs, _ = env.reset(seed=seed)
    total = 0.0
    actions = []
    new_cells = 0
    n = int(env.action_space.n)
    while True:
        s = key(obs)
        values = table.get(s, [0.0] * n)
        if policy == "random" or (policy == "train" and rng.random() < epsilon):
            action = rng.randrange(n)
        elif policy == "diagonal":
            action = env.directions.index((1, 1))
        else:
            action = best(values)
        obs, reward, ended, limited, info = env.step(action)
        if policy == "train":
            # This is a finite scouting task. No bootstrap past its deadline.
            future = 0 if ended or limited else max(table.get(key(obs), [0.0] * n))
            values[action] += ALPHA * (reward + GAMMA * future - values[action])
            table[s] = values
        actions.append(action)
        total += reward
        new_cells += info["explored"]
        if ended or limited:
            return dict(policy=policy, seed=seed, success=info["success"], frame=obs["frame"],
                        alive=bool(obs["hp"]), truncated=limited, new_cells=new_cells,
                        reward=total, actions=actions)


def summary(rows):
    return dict(episodes=len(rows), successes=sum(r["success"] for r in rows),
                mean_reward=mean(r["reward"] for r in rows),
                mean_frames=mean(r["frame"] for r in rows), alive=sum(r["alive"] for r in rows))


def run(env, output, episodes, tests, seed):
    # Draw without replacement. Evaluation uses a different part of the seed
    # range and is independent of how many training episodes were requested.
    train = Random(seed).sample(range(2**30), episodes)
    held_out = Random(seed + 1).sample(range(2**30, 2**31), tests)
    rng = Random(seed + 2)
    table = {}
    cfg = dict(seed=seed, episodes=episodes, tests=tests, ticks=env.ticks, horizon=env.horizon,
               alpha=ALPHA, gamma=GAMMA, cell_bin=BINS, directions=env.directions)
    with (output / "train.jsonl").open("x") as log:
        for i, game_seed in enumerate(train):
            epsilon = max(0.05, 1.0 - i / (0.8 * episodes))
            row = episode(env, game_seed, "train", table, rng, epsilon)
            print(json.dumps(dict(row, epsilon=epsilon)), file=log)
    model = output / "model.json"
    model.write_text(json.dumps(dict(config=cfg, q=table), indent=2) + "\n")
    # Evaluate the checkpoint that was actually written. No updates in eval.
    table = json.loads(model.read_text())["q"]
    report = {}
    with (output / "eval.jsonl").open("x") as log:
        for policy in ("learned", "random", "diagonal"):
            rows = [episode(env, s, policy, table, Random(seed ^ s)) for s in held_out]
            for row in rows:
                print(json.dumps(row), file=log)
            report[policy] = summary(rows)
    (output / "summary.json").write_text(json.dumps(report, indent=2) + "\n")
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True, help="A new directory")
    parser.add_argument("--episodes", type=int, default=512)
    parser.add_argument("--tests", type=int, default=64)
    parser.add_argument("--seed", type=int, default=20261228)
    parser.add_argument("--exe", type=Path)
    args = parser.parse_args()
    if not (1 <= args.episodes <= 2**30 and 1 <= args.tests <= 2**30):
        parser.error("Episode counts must be positive and fit the seed range")
    args.output.mkdir(parents=True, exist_ok=False)
    with ScoutEnv(exe=args.exe) as gym:
        print(json.dumps(run(gym, args.output, args.episodes, args.tests, args.seed), indent=2))


if __name__ == "__main__":
    main()
