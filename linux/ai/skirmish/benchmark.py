# SPDX-License-Identifier: GPL-3.0-or-later
"""Measure native resets and fixed no-op steps on an installed map. No policy or training."""
import argparse
import json
from pathlib import Path
from statistics import median
from time import perf_counter

from .game import ENGINE, Battle, BattlePair


def _same(left, right):
    if isinstance(left, tuple):
        return len(left) == len(right) and all(_same(a, b) for a, b in zip(left, right))
    if isinstance(left, dict):
        return left.keys() == right.keys() and all(_same(v, right[k]) for k, v in left.items())
    if hasattr(left, "shape"):
        return left.shape == right.shape and left.dtype == right.dtype and (left == right).all()
    return left == right


def measure(mode, game_dir, *, engine=ENGINE, map_name=None, seed=12345, fog=True, ticks=12, steps=200, rounds=4):
    """Return cold setup, warm reset times and throughput without logging or screenshots."""
    if mode not in ("raw", "raw-duel", "gym", "duel") or steps < 1 or rounds < 1:
        raise ValueError("Choose raw, raw-duel, gym or duel and positive steps and rounds")
    paired = mode in ("duel", "raw-duel")
    rl = mode in ("gym", "duel")
    options = dict(engine=engine, map_name=map_name, fog=fog)
    if rl:
        from .rl import BattleDuel, BattleEnv
        cls = BattleDuel if paired else BattleEnv
        options.update(ticks=ticks, max_frames=ticks*steps)
    else:
        cls = BattlePair if paired else Battle
        options.update(seed=seed)
        if not paired:
            options.update(reusable=True, survey_ticks=0)
    rows = []
    start = perf_counter()
    with cls(game_dir, **options) as worker:
        for i in range(rounds):
            if i:
                start = perf_counter()
            if rl:
                initial, info = worker.reset(seed=seed)
                match = (info[0] if paired else info)["match"]
            else:
                initial = worker.reset(seed=seed) if i else worker.state
                match = worker.match[0] if paired else worker.match
            reset = perf_counter() - start

            started = perf_counter()
            for n in range(1, steps + 1):
                if rl:
                    last = worker.step(0, 0) if paired else worker.step(0)
                    _, _, terminated, truncated, info = last
                    if terminated or truncated:
                        break
                else:
                    last = worker.step(ticks=ticks)
                    if (last[0] if paired else last)["result"] != "running":
                        break
            elapsed = perf_counter() - started
            end = info if rl else last
            end = end[0] if paired else end
            # Keep comparisons outside both measured intervals.
            if not i:
                reference = initial, last
            elif not _same(reference, (initial, last)):
                raise RuntimeError(f"{mode}: seed {seed} returned different initial or final snapshots on run {i+1}")
            rows.append(dict(setup_s=reset, stepping_s=elapsed, steps=n, frames=end["frame"],
                             result=end["result"], steps_per_s=n/elapsed, frames_per_s=end["frame"]/elapsed))
    warm = rows[1:] or rows
    return dict(mode=mode, map=match["map"], seed=seed, fog=fog, ticks=ticks, rounds=rows,
                cold_s=rows[0]["setup_s"], warm_s=median(r["setup_s"] for r in warm) if rounds > 1 else None,
                steps_per_s=median(r["steps_per_s"] for r in warm),
                frames_per_s=median(r["frames_per_s"] for r in warm),
                including_setup_steps_per_s=sum(r["steps"] for r in rows) /
                sum(r["setup_s"] + r["stepping_s"] for r in rows))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-dir", type=Path, required=True)
    parser.add_argument("--engine", type=Path, required=ENGINE is None, default=ENGINE)
    parser.add_argument("--map", dest="map_name")
    parser.add_argument("--mode", choices=("all", "raw", "raw-duel", "gym", "duel"), default="all")
    parser.add_argument("--seed", type=int, default=12345)
    parser.add_argument("--ticks", type=int, default=12)
    parser.add_argument("--steps", type=int, default=200)
    parser.add_argument("--rounds", type=int, default=4)
    parser.add_argument("--no-fog", dest="fog", action="store_false")
    args = vars(parser.parse_args())
    mode = args.pop("mode")
    try:
        for name in (("raw", "raw-duel", "gym", "duel") if mode == "all" else (mode,)):
            print(json.dumps(measure(name, **args), ensure_ascii=False), flush=True)
    except (OSError, ValueError, ImportError, RuntimeError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
