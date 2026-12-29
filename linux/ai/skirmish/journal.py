# SPDX-License-Identifier: GPL-3.0-or-later
"""One flushed post-step record for either raw orders or Gymnasium decisions."""
from base64 import b64encode
from io import BytesIO
import json
from pathlib import Path


def _jpeg(pixels):
    if pixels is None:
        return None
    from PIL import Image
    # Pillow names the packed channels from the least significant bit.
    image = Image.frombytes("RGB", (800, 600), pixels, "raw", "BGR;16")
    with BytesIO() as output:
        image.save(output, format="JPEG", quality=85, subsampling=0)
        return b64encode(output.getvalue()).decode("ascii")


class Recorder:
    def __init__(self, path, *, labels, record_world, record_screen):
        if type(record_world) is not bool or record_world and (path is None or labels is not True):
            raise ValueError("record_world=True requires both labels=True and a record file")
        if type(record_screen) is not bool or record_screen and path is None:
            raise ValueError("record_screen=True requires a record file")
        if record_screen:
            try:
                from PIL import Image  # noqa: F401
            except ImportError as exc:
                raise ImportError("Install Pillow to include screens in a recording") from exc
        self.path = Path(path) if path is not None else None
        self.world = record_world
        self.screens = record_screen

    def __bool__(self):
        return self.path is not None

    def __enter__(self):
        self._file = self.path.open("x", encoding="utf-8")
        self.episode = 0
        return self

    def __exit__(self, *exc):
        self._file.close()

    def start(self, games, *, rl=False):
        self.episode += 1
        self.write(games, [()] * len(games), 0, 0, rewards=[0.0] * len(games) if rl else None)

    def decision(self, game, actions, ticks):
        """Keep the original --record pre-step layout for existing readers."""
        row = dict(state=game.state, actions=actions, ticks=ticks)
        if self.screens:
            row["screen_jpeg"] = _jpeg(game.screen())
        if self.world:
            row["world"] = game.world(terrain=True)
        self._append(row)

    def write(self, games, commands, requested, advanced, *, indices=None, rewards=None,
              invalid=None, truncated=False):
        players = []
        for i, game in enumerate(games):
            if game.state["result"] == "running":
                game.survey()  # Already fetched for Gymnasium.
            player = dict(match=game.match, state=game.state, actions=commands[i],
                          action=indices[i] if indices is not None else None,
                          reward=rewards[i] if rewards is not None else None,
                          invalid_action=invalid[i] if invalid is not None else False)
            if self.screens:
                player["screen_jpeg"] = _jpeg(game.screen())
            players.append(player)
        state = games[0].state
        row = dict(format="ra2.battle.v1", episode=self.episode, frame=state["frame"],
                   requested=requested, advanced=advanced, terminated=state["result"] != "running",
                   truncated=truncated, players=players,
                   world=games[0].world(terrain=True) if self.world else None)
        self._append(row)

    def _append(self, row):
        self._file.write(json.dumps(row, ensure_ascii=False, allow_nan=False, separators=(",", ":")) + "\n")
        self._file.flush()
