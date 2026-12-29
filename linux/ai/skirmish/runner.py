# SPDX-License-Identifier: GPL-3.0-or-later
"""One complete skirmish using a supplied policy or the bundled commander."""
from collections import Counter
from contextlib import nullcontext
from functools import partial
from pathlib import Path

from .commander import Commander
from .game import Battle, ENGINE, _batch, number
from .journal import Recorder
from .rendezvous import Rendezvous
from .video import recording
from .volley import Volley

STRATEGIES = ("auto", "combined", "covert", "commando", "rally", "volley")


def strategy_policy(strategy, tank_delay=None):
    """Use the same selection and opening delay for the CLI and Python."""
    if strategy not in STRATEGIES:
        raise ValueError(f"Expected one of {', '.join(STRATEGIES)}")
    if strategy == "rally":
        return partial(Rendezvous, tank_delay=tank_delay)
    if strategy == "volley":
        return partial(Volley, tank_delay=tank_delay)
    return partial(Commander, strategy=strategy, tank_delay=tank_delay)


def play(game_dir, *, policy=None, strategy=None, engine=ENGINE, player="Russians", enemy="Americans",
         map_name=None, seed=12345, swap=False, ticks=12, limit=36000, record=None, video=None,
         survey_ticks=180, follow=None, fog=False, record_world=False, record_screen=False):
    """Run one offline match. policy(match, arsenal=...) returns an object with decide(state).

    Select an included strategy or pass a custom policy factory. Each decision
    returns a list of game commands. The policy receives no end-of-game
    observations. The result includes the final score, order counts and any rejected
    commands. A frame limit is a timeout even if one side has taken the lead.
    Set follow to a friendly unit type for a tracking camera. Keep it fixed in
    paired runs, even without a video, since the viewport can affect discovery.
    """
    number(ticks, 1, 4096, "ticks")
    number(limit, 1, 2**31 - 1, "limit")
    if strategy is not None and policy is not None:
        raise ValueError("Choose strategy or policy, not both")
    if policy is None:
        policy = strategy_policy("auto" if strategy is None else strategy)
    if record is not None:
        record = Path(record)
        if video is not None and record.resolve() == Path(video).resolve():
            raise ValueError("record and video need different output files")
    if video is not None and record_screen:
        raise ValueError("Choose video or record_screen, both require the display pipe")
    journal = Recorder(record, labels=record_world, record_world=record_world, record_screen=record_screen)
    errors = Counter()
    commands = Counter()
    first_contact = None
    with (
        recording(video) as pipe,
        journal if journal else nullcontext() as log,
        Battle(game_dir, engine=engine, seed=seed, map_name=map_name, swap=swap,
               player=player, enemy=enemy, capture_fd=pipe, survey_ticks=survey_ticks, follow=follow,
               fog=fog, reusable=record_world, labels=record_world, screens=record_screen) as game,
    ):
        bot = policy(game.match, arsenal=game.arsenal)
        state = game.state
        while True:
            running = state["result"] == "running"
            if running and first_contact is None and state["obs"]["contacts"]:
                first_contact = state["frame"]
            advance = min(ticks, limit - state["frame"]) if running else 0
            actions = _batch(bot.decide(state)) if advance else ()
            if log:
                log.decision(game, actions, advance)
            if not advance:
                break
            commands.update(cmd[0] for cmd in actions)
            state = game.step(actions, advance)
            errors.update(e for e in state["orders"] if e)
        return dict(match=game.match, result="timeout" if running else state["result"],
                    frame=state["frame"], first_contact=first_contact, commands=dict(commands),
                    rejected=dict(errors), report=state.get("report"))
