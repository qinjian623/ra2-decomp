# SPDX-License-Identifier: GPL-3.0-or-later
"""One isolated native game process per match. No external Python packages."""
import json
import os
from pathlib import Path
import select
import subprocess
import sys
from time import monotonic

# A moved Linux package needs its bundled loader rather than the build
# machine's absolute ELF interpreter. The launcher also works in the checkout.
_PACKAGE = Path(__file__).resolve().parent
ENGINE = (_PACKAGE.parent.parent / "toolchain/run.sh"
          if sys.platform == "linux" and _PACKAGE.parts[-3:] == ("linux", "ai", "skirmish") else None)
_PREFIX = b"@SKIRMISH "
_ARITY = {"move": (3,), "attack_move": (3,), "attack": (2,), "stop": (1,),
          "capture": (2,), "enter": (2,), "disguise": (2,), "infiltrate": (2,),
          "harvest": (3,), "place_near": (2,), "cancel_ready": (0,),
          "deploy": (1,), "place": (0, 2), "produce": (1,)}


def number(value, low, high, field):
    if type(value) is not int or not low <= value <= high:
        raise ValueError(f"{field} must be an integer between {low} and {high}")
    return value


def identifier(item):
    if (type(item) is not str or not 0 < len(item) <= 32 or not item.isascii()
            or not all(c.isalnum() or c in "_-" for c in item)):
        raise ValueError("Expected a rules identifier like NAPOWR")
    return item


def encode(action):
    if not isinstance(action, (tuple, list)) or not action or type(action[0]) is not str:
        raise ValueError('Expected an action like ("move", 4, 35, 79)')
    name, *args = action
    if len(args) not in _ARITY.get(name, ()):
        raise ValueError(f"Invalid action or argument count: {name!r}")
    if name == "produce":
        identifier(args[0])
    else:
        for n in args:
            number(n, 0, 2**31 - 1, name)
    return " ".join(map(str, action))


class _Process:
    def __init__(self, engine, directory, args, capture_fd=None):
        if engine is None:
            raise ValueError("Supply engine= or --engine pointing to ra2-linux/ra2 or RA2.app")
        program = Path(engine).expanduser().resolve()
        if program.suffix.lower() == ".app" and program.is_dir():
            program = program / "Contents/MacOS/RA2"
        self.args = [program, "--game-dir", Path(directory).expanduser().resolve(), "--bot-skirmish", *args]
        self.pipes = ()
        if capture_fd is not None:
            self.args.extend(["--capture-fd", str(capture_fd)])
            self.pipes = (capture_fd,)
        self.tail = bytearray()
        self.data = bytearray()

    def __enter__(self):
        self.tail.clear()
        self.data.clear()
        self.proc = subprocess.Popen(self.args, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                     stderr=subprocess.STDOUT, bufsize=0, pass_fds=self.pipes)
        return self

    def receive(self):
        deadline = monotonic() + 90
        while True:
            while b"\n" in self.data:
                line, _, self.data = self.data.partition(b"\n")
                if line.startswith(_PREFIX):
                    result = json.loads(line[len(_PREFIX):])
                    if isinstance(result, dict) and "error" in result:
                        raise RuntimeError(result["error"])
                    return result
                self.tail.extend(line + b"\n")
                del self.tail[:-1500]
            wait = deadline - monotonic()
            if wait <= 0 or not select.select([self.proc.stdout], [], [], wait)[0]:
                raise TimeoutError("No engine response within 90 seconds")
            chunk = os.read(self.proc.stdout.fileno(), 65536)
            if not chunk:
                diagnostic = (self.tail + self.data).decode(errors="replace").strip()
                raise RuntimeError(f"Engine stopped (exit {self.proc.wait(timeout=10)}): {diagnostic}")
            self.data.extend(chunk)

    def __exit__(self, exc, *_):
        try:
            extra, _ = self.proc.communicate(timeout=10)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.communicate()
            if exc is None:
                raise TimeoutError("Engine did not shut down") from None
        else:
            if exc is None and self.proc.returncode:
                raise RuntimeError(f"Engine exited with {self.proc.returncode}: "
                                   f"{extra[-800:].decode(errors='replace')}")


def list_maps(game_dir, *, engine=ENGINE):
    """Official two-player Battle maps and their public starting points."""
    with _Process(engine, game_dir, ["--list-maps"]) as game:
        return game.receive()


def list_countries(game_dir, *, engine=ENGINE):
    """Country identifiers offered in the installed skirmish menu."""
    with _Process(engine, game_dir, ["--list-countries"]) as game:
        return game.receive()


class Battle:
    """Use with a context manager. Read state, then submit a batch and advance."""

    def __init__(self, game_dir, *, engine=ENGINE, seed=12345, swap=False, map_name=None,
                 player="Russians", enemy="Americans", capture_fd=None, survey_ticks=180, follow=None):
        self.survey_ticks = number(survey_ticks, 0, 2**31 - 1, "survey_ticks")
        args = ["--seed", str(number(seed, 0, 2**31 - 1, "seed"))]
        for option, name in (("--player", player), ("--enemy", enemy)):
            if not isinstance(name, str) or not name or name.startswith("-") or len(name) > 64:
                raise ValueError(f"Invalid country for {option}")
            args.extend((option, name))
        if not isinstance(swap, bool):
            raise ValueError("swap must be a boolean")
        if swap:
            args.append("--swap")
        if follow is not None:
            name = identifier(follow).upper()
            if name.startswith("-"):
                raise ValueError("Expected a unit type like BORIS for follow")
            args.extend(["--follow", name])
        if map_name is not None:
            if not isinstance(map_name, str) or not map_name.strip() or map_name.startswith("-"):
                raise ValueError("Expected an official map filename from list_maps()")
            args.extend(["--map", map_name])
        self.link = _Process(engine, game_dir, args, capture_fd)
        self.state = None
        self._open = False

    def __enter__(self):
        if self._open:
            raise RuntimeError("This Battle is already open")
        self.link.__enter__()
        try:
            self.state = self.link.receive()
            self.match = self.state["match"]
            if self.match["difficulty"] != 0 or self.match["ai_triggers"] <= 0:
                raise RuntimeError("Expected the built-in highest difficulty with active AI tables")
            self._arsenal = None
            self._next_survey = 1
            self._yard_available = False
            self._miners = 0
            self._open = True
            return self
        except BaseException as exc:
            self.state = None
            self.link.__exit__(type(exc), exc, exc.__traceback__)
            raise

    def _request(self, message):
        # Once data is sent, a late or malformed reply cannot be paired with
        # another command. Only restore state after validating the response.
        self.state = None
        if self.link.proc.stdin.write(message) != len(message):
            raise RuntimeError("Incomplete command")
        reply = self.link.receive()
        if not isinstance(reply, dict):
            raise RuntimeError("Invalid engine response")
        return reply

    @property
    def arsenal(self):
        """Public unit and weapon types from this map's rules, independent of either army."""
        if not self.state or self.state["result"] != "running":
            raise RuntimeError("No active match")
        if self._arsenal is None:
            current = self.state
            catalog = self._request(b"arsenal\n")
            if not catalog or any(not isinstance(t, dict) or "weapons" not in t for t in catalog.values()):
                raise RuntimeError("Invalid weapons catalog")
            self._arsenal = catalog
            self.state = current
        return self._arsenal

    def survey(self):
        """Read visible terrain, ore and legal naval yards without advancing time."""
        if not self.state or self.state["result"] != "running":
            raise RuntimeError("No active match")
        if "survey" not in self.state:
            current = self.state
            data = self._request(b"survey\n")
            current["survey"] = dict(**data["terrain"], sites=data["sites"])
            self._next_survey = current["frame"] + self.survey_ticks
            self.state = current
        return self.state["survey"]

    def step(self, actions=(), ticks=12):
        if not self.state or self.state["result"] != "running":
            raise RuntimeError("No active match")
        fields = ["step " + str(number(ticks, 1, 4096, "ticks"))]
        for action in actions:
            if len(fields) > 64:
                raise ValueError("Up to 64 orders per step")
            fields.append(encode(action))
        message = ("\t".join(fields) + "\n").encode("ascii")
        previous = self.state["frame"]
        reply = self._request(message)
        if (not isinstance(reply.get("orders"), list) or len(reply["orders"]) != len(fields) - 1
                or reply.get("result") not in ("running", "victory", "defeat", "aborted")
                or (reply["result"] == "running" and reply.get("frame") != previous + ticks)):
            raise RuntimeError("Inconsistent engine response")
        self.state = reply
        if self.survey_ticks and reply["result"] == "running":
            production = reply["production"]
            # A building order may fill the construction queue again this
            # very step. Check the coast as soon as a yard becomes available.
            yards = any(t in production["available"] for t in ("GAYARD", "NAYARD", "YAYARD"))
            miners = sum(u["name"] in ("CMIN", "HARV") for u in reply["obs"]["own"])
            if (reply["frame"] >= self._next_survey or (yards and not self._yard_available)
                    or production["ready"] or miners > self._miners):
                self.survey()
            self._yard_available = yards
            self._miners = miners
        return self.state

    def __exit__(self, *exc):
        self.state = None
        self._open = False
        self.link.__exit__(*exc)
