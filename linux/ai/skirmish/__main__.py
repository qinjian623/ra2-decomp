# SPDX-License-Identifier: GPL-3.0-or-later
"""Run a scripted commander against the installed skirmish AI."""
import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from contextlib import nullcontext
from itertools import product
import json
from pathlib import Path
import sys

from .game import ENGINE, list_countries, list_maps
from .runner import STRATEGIES, play as play_match, strategy_policy


def play(args):
    policy = strategy_policy(args.strategy, args.tank_delay)
    return play_match(args.game_dir, engine=args.engine, policy=policy, seed=args.seed, map_name=args.map,
                      swap=args.swap, player=args.player, enemy=args.enemy, limit=args.limit,
                      ticks=args.ticks, record=args.record, video=args.video, follow=args.follow, fog=args.fog,
                      record_screen=args.record_screen, record_world=args.record_world)


def series(args):
    """Play each requested pairing once per starting position, including mirrors."""
    if args.record or args.video:
        raise ValueError("--record and --video are for a single match. Use --series for multiple results")
    roster = {c["name"].casefold(): c["name"] for c in list_countries(args.game_dir, engine=args.engine)}

    def select(name):
        if name.casefold() == "all":
            return list(roster.values())
        if name.casefold() not in roster:
            raise ValueError(f"Unknown country {name!r}. See --list-countries")
        return [roster[name.casefold()]]

    starts = [False, True] if args.both_starts else [args.swap]
    cases = [argparse.Namespace(**(vars(args) | dict(player=p, enemy=e, swap=b)))
             for p, e, b in product(select(args.player), select(args.enemy), starts)]
    if not cases:
        raise RuntimeError("No playable countries")
    counts = Counter()
    rows = []
    with (args.series.open("x", encoding="utf-8") if args.series else nullcontext()) as log:
        with ThreadPoolExecutor(min(args.jobs, len(cases))) as pool:
            for case, outcome in zip(cases, pool.map(play, cases)):
                result = dict(**outcome, swap=case.swap, strategy=case.strategy, tank_delay=case.tank_delay,
                              ticks=case.ticks, limit=case.limit)
                counts[result["result"]] += 1
                if log:
                    print(json.dumps(result, ensure_ascii=False), file=log, flush=True)
                else:
                    rows.append(result)
    summary = dict(games=len(cases), victory=counts["victory"], defeat=counts["defeat"],
                   timeout=counts["timeout"], aborted=counts["aborted"])
    if rows:
        summary["results"] = rows
    else:
        summary["series"] = str(args.series)
    return summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-dir", type=Path, required=True)
    parser.add_argument("--engine", type=Path, default=ENGINE, required=ENGINE is None,
                        help="Path to ra2-linux/ra2 or RA2.app")
    catalog = parser.add_mutually_exclusive_group()
    catalog.add_argument("--list-maps", action="store_true")
    catalog.add_argument("--list-countries", action="store_true", help="List playable countries and sides")
    parser.add_argument("--player", default="Russians", help="Script's country or all (default Russians)")
    parser.add_argument("--enemy", default="Americans", help="Computer's country or all (default Americans)")
    parser.add_argument("--map", help="Official two-player map filename (default Dune Patrol)")
    parser.add_argument("--strategy", choices=STRATEGIES, default="auto",
                        help="Adaptive play, combined arms, raids, early hero, Yuri's opening rendezvous, or split fire")
    parser.add_argument("--seed", type=int, default=12345)
    start = parser.add_mutually_exclusive_group()
    start.add_argument("--swap", action="store_true", help="Swap player and computer starting positions")
    start.add_argument("--both-starts", action="store_true", help="Play each pairing from both positions")
    parser.add_argument("--series", type=Path, help="Write one result per match to a new JSONL file")
    parser.add_argument("--jobs", type=int, default=1, help="Concurrent games in a series (default 1)")
    parser.add_argument("--tank-delay", type=int, help="Override the delay between the infantry and tank waves")
    parser.add_argument("--limit", type=int, default=36000)
    parser.add_argument("--ticks", type=int, default=12, help="Frames between decisions")
    parser.add_argument("--record", type=Path, help="New JSONL file of player observations and orders")
    parser.add_argument("--record-screen", action="store_true", help="Include the player display in --record (Pillow)")
    parser.add_argument("--record-world", action="store_true", help="Include hidden map and both armies in --record")
    parser.add_argument("--fog", action="store_true", help="Return explored cells to fog after units leave")
    parser.add_argument("--video", type=Path, help="New silent MP4 of the player display (requires FFmpeg)")
    parser.add_argument("--follow", metavar="TYPE", help="Follow a friendly unit type, e.g. BORIS, even without video")
    args = parser.parse_args()
    if not 1 <= args.ticks <= 4096 or args.limit < 1 or (args.tank_delay is not None and args.tank_delay < 0):
        parser.error("Expected ticks 1..4096, positive frame limit and non-negative tank delay")
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    if (args.record_screen or args.record_world) and args.record is None:
        parser.error("--record-screen and --record-world require --record FILE")
    try:
        if args.list_maps:
            for row in list_maps(args.game_dir, engine=args.engine):
                print(row["map"], row["title"], *row["size"], sep="\t")
            return 0
        if args.list_countries:
            for row in list_countries(args.game_dir, engine=args.engine):
                print(row["name"], row["side"], sep="\t")
            return 0
        if args.series or args.both_starts or "all" in (args.player.casefold(), args.enemy.casefold()):
            summary = series(args)
            print(json.dumps(summary, ensure_ascii=False))
            return 1 if summary["aborted"] else 2 if summary["timeout"] else 0
        outcome = play(args)
        print(json.dumps(outcome, ensure_ascii=False))
        return 0 if outcome["result"] in ("victory", "defeat") else 2
    except (ValueError, OSError, RuntimeError, ImportError) as exc:
        print(f"skirmish: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
