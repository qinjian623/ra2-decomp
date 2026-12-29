# SPDX-License-Identifier: GPL-3.0-or-later
"""Run a scripted commander against the installed skirmish AI."""
import argparse
from collections import Counter
from contextlib import nullcontext
import json
from pathlib import Path
import sys

from .game import Battle, ENGINE, list_maps
from .commander import Commander
from .video import recording


def play(args):
    if args.record and args.video and args.record.resolve() == args.video.resolve():
        raise ValueError("--record and --video need different output files")
    errors = Counter()
    commands = Counter()
    first_contact = None
    with (
        recording(args.video) as pipe,
        args.record.open("x", encoding="utf-8") if args.record else nullcontext() as log,
        Battle(args.game_dir, engine=args.engine, seed=args.seed, map_name=args.map, swap=args.swap,
               capture_fd=pipe) as game,
    ):
        bot = Commander(game.match, tank_delay=args.tank_delay)
        state = game.state
        while True:
            running = state["result"] == "running"
            if running and first_contact is None and state["obs"]["contacts"]:
                first_contact = state["frame"]
            advance = min(args.ticks, args.limit - state["frame"]) if running else 0
            actions = bot.decide(state) if advance else []
            if log:
                log.write(json.dumps({"state": state, "actions": actions, "ticks": advance},
                                     ensure_ascii=False, separators=(",", ":")) + "\n")
            if not advance:
                break
            commands.update(cmd[0] for cmd in actions)
            state = game.step(actions, advance)
            errors.update(e for e in state["orders"] if e)
        return dict(match=game.match, result="timeout" if running else state["result"],
                    frame=state["frame"], first_contact=first_contact, commands=dict(commands),
                    rejected=dict(errors), report=state.get("report"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-dir", type=Path, required=True)
    parser.add_argument("--engine", type=Path, default=ENGINE)
    parser.add_argument("--list-maps", action="store_true")
    parser.add_argument("--map", help="Official two-player map filename (default Dune Patrol)")
    parser.add_argument("--seed", type=int, default=12345)
    parser.add_argument("--swap", action="store_true", help="Swap player and computer starting positions")
    parser.add_argument("--tank-delay", type=int, default=780, help="Wait this many game frames before sending tanks")
    parser.add_argument("--limit", type=int, default=36000)
    parser.add_argument("--ticks", type=int, default=12, help="Frames between decisions")
    parser.add_argument("--record", type=Path, help="New JSONL file of player observations and orders")
    parser.add_argument("--video", type=Path, help="New silent MP4 of the player display (requires FFmpeg)")
    args = parser.parse_args()
    if not 1 <= args.ticks <= 4096 or args.limit < 1 or args.tank_delay < 0:
        parser.error("Expected ticks 1..4096, positive frame limit and non-negative tank delay")
    try:
        if args.list_maps:
            for row in list_maps(args.game_dir, engine=args.engine):
                print(row["map"], row["title"], *row["size"], sep="\t")
            return 0
        outcome = play(args)
        print(json.dumps(outcome, ensure_ascii=False))
        return 0 if outcome["result"] in ("victory", "defeat") else 2
    except (ValueError, OSError, RuntimeError) as exc:
        print(f"skirmish: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
