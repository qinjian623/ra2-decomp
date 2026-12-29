# SPDX-License-Identifier: GPL-3.0-or-later
"""Offline Battle mode using the player's installed game data."""
from .commander import Commander
from .game import Battle, BattlePair, list_countries, list_maps
from .rendezvous import Rendezvous
from .runner import play
from .volley import Volley

__all__ = ["Battle", "BattlePair", "Commander", "Rendezvous", "Volley", "list_countries", "list_maps", "play"]


def __getattr__(name):
    # The CLI, viewer and raw engine client also run with python -S.
    if name in ("BattleEnv", "BattleDuel", "BattleFeatures"):
        try:
            from . import rl
        except ModuleNotFoundError as exc:
            if exc.name in ("gymnasium", "numpy"):
                raise ImportError("Install ra2skirmish[rl] for the Gymnasium environments") from exc
            raise
        return getattr(rl, name)
    raise AttributeError(f"module {__name__!r} has no attribute {name!r}")
