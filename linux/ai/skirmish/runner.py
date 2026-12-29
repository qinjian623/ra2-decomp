# SPDX-License-Identifier: GPL-3.0-or-later
"""One complete skirmish using a supplied policy or the bundled commander."""
from collections import Counter
from contextlib import nullcontext
from functools import partial
import json
from pathlib import Path

from .commander import Commander
from .game import Battle, ENGINE, number
from .video import recording


def play(game_dir, *, policy=None, strategy=None, engine=ENGINE, player="Russians", enemy="Americans",
         map_name=None, seed=12345, swap=False, ticks=12, limit=36000, record=None, video=None, survey_ticks=180):
    """Run one offline match. policy(match, arsenal=...) returns an object with decide(state).

    Select an included strategy or pass a custom policy factory. Each decision
    returns a list of game commands. The policy receives no end-of-game
    observations. The result includes the final score, order counts and any rejected
    commands. A frame limit is a timeout even if one side has taken the lead.
    """
    number(ticks, 1, 4096, "ticks")
    number(limit, 1, 2**31 - 1, "limit")
    if strategy is not None and policy is not None:
        raise ValueError("Choose strategy or policy, not both")
    if strategy not in (None, "auto", "combined", "covert"):
        raise ValueError("Expected auto, combined or covert strategy")
    if policy is None:
        policy = partial(Commander, strategy=strategy or "auto")
    if record is not None:
        record = Path(record)
        if video is not None and record.resolve() == Path(video).resolve():
            raise ValueError("record and video need different output files")
    errors = Counter()
    commands = Counter()
    first_contact = None
    with (
        recording(video) as pipe,
        record.open("x", encoding="utf-8") if record is not None else nullcontext() as log,
        Battle(game_dir, engine=engine, seed=seed, map_name=map_name, swap=swap,
               player=player, enemy=enemy, capture_fd=pipe, survey_ticks=survey_ticks) as game,
    ):
        bot = policy(game.match, arsenal=game.arsenal)
        state = game.state
        while True:
            running = state["result"] == "running"
            if running and first_contact is None and state["obs"]["contacts"]:
                first_contact = state["frame"]
            advance = min(ticks, limit - state["frame"]) if running else 0
            actions = list(bot.decide(state)) if advance else []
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
