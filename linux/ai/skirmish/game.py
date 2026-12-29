# SPDX-License-Identifier: GPL-3.0-or-later
"""Native offline battle controls. No external Python packages."""
from functools import lru_cache
from itertools import islice
import json
import os
from pathlib import Path
import select
import socket
from contextlib import ExitStack
import subprocess
import sys
from time import monotonic

from .journal import Recorder

# A moved Linux package needs its bundled loader rather than the build
# machine's absolute ELF interpreter. The launcher also works in the checkout.
_PACKAGE = Path(__file__).resolve().parent
ENGINE = (_PACKAGE.parent.parent / "toolchain/run.sh"
          if sys.platform == "linux" and _PACKAGE.parts[-3:] == ("linux", "ai", "skirmish") else None)
_PREFIX = b"@SKIRMISH "
PROBE_BATCH = 512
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
    if not isinstance(action, (tuple, list)) or not 1 <= len(action) <= 4 or type(action[0]) is not str:
        raise ValueError('Expected an action like ("move", 4, 35, 79)')
    try:
        return _encode(*action)
    except TypeError as exc:
        raise ValueError("Expected a rules name or integer order arguments") from exc


@lru_cache(maxsize=4096, typed=True)
def _encode(name, *args):
    # Only cache the wire spelling. typed=True keeps True separate from id 1.
    # The game still checks every candidate again at the current simulation tick.
    if len(args) not in _ARITY.get(name, ()):
        raise ValueError(f"Invalid action or argument count: {name!r}")
    if name == "produce":
        identifier(args[0])
    else:
        for n in args:
            number(n, 0, 2**31 - 1, name)
    return " ".join(map(str, (name, *args)))


def _batch(actions):
    # A generator may reuse a mutable command buffer. Freeze each order
    # before requesting the next one, including one overflow item to reject.
    return tuple(tuple(a) if isinstance(a, list) else a for a in islice(actions, 65))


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
        self.screens = False
        self._reader = None

    def __enter__(self):
        self.tail.clear()
        self.data.clear()
        args, pipes = self.args, self.pipes
        writer = None
        if self.screens:
            self._reader, writer = os.pipe()
            args = [*args, "--screen-fd", str(writer)]
            pipes = (*pipes, writer)
        try:
            self.proc = subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                         stderr=subprocess.STDOUT, bufsize=0, pass_fds=pipes)
        except BaseException:
            self._close_reader()
            raise
        finally:
            if writer is not None:
                os.close(writer)
        return self

    def _close_reader(self):
        if self._reader is not None:
            os.close(self._reader)
            self._reader = None

    def read_screen(self):
        # A separate pipe keeps game diagnostics out of the RGB565 data.
        deadline = monotonic() + 90
        data = bytearray()
        while len(data) < 960000:
            wait = deadline - monotonic()
            if wait <= 0 or not select.select([self._reader], [], [], wait)[0]:
                raise TimeoutError("Timed out reading the game screen")
            chunk = os.read(self._reader, 960000 - len(data))
            if not chunk:
                raise RuntimeError("Incomplete game screen")
            data.extend(chunk)
        return bytes(data)

    def receive(self):
        deadline = monotonic() + 90
        while True:
            while b"\n" in self.data:
                line, _, self.data = self.data.partition(b"\n")
                if line.startswith(_PREFIX):
                    result = json.loads(line[len(_PREFIX):])
                    if isinstance(result, dict) and "error" in result:
                        diagnostic = self.tail[-300:].decode(errors="replace").strip()
                        if result["error"] in ("desync", "order_exchange_failed") and diagnostic:
                            raise RuntimeError(f"{result['error']}: {diagnostic}")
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
        self._close_reader()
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
                 player="Russians", enemy="Americans", capture_fd=None, survey_ticks=180, follow=None,
                 reusable=False, fog=False, labels=False, screens=False,
                 record=None, record_world=False, record_screen=False):
        self._log = Recorder(record, labels=labels, record_world=record_world, record_screen=record_screen)
        # Recording needs per-cell sight and, optionally, one last world()
        # after a natural termination. Leave the worker open in that case.
        if self._log and reusable is False:
            reusable = True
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
        for flag, value in (("--reuse", reusable), ("--labels", labels), ("--fog", fog)):
            if not isinstance(value, bool):
                raise ValueError(f"{flag} must be a boolean")
            if value:
                args.append(flag)
        self.reusable = reusable
        self.labels = labels
        self._seat = None
        if type(screens) is not bool or (screens or record_screen) and capture_fd is not None:
            raise ValueError("Choose screens=True or a video capture pipe")
        self.link = _Process(engine, game_dir, args, capture_fd)
        self.link.screens = screens or record_screen
        self.state = None
        self._open = False

    def __enter__(self):
        if self._open:
            raise RuntimeError("This Battle is already open")
        with ExitStack() as stack:
            if self._log:
                stack.enter_context(self._log)
            stack.enter_context(self.link)
            try:
                self._initial()
                if self._log:
                    self._log.start((self,))
            except BaseException:
                self.state = None
                self._open = False
                raise
            self._stack = stack.pop_all()
        return self

    def _initial(self):
        reply = self.link.receive()
        if (not isinstance(reply, dict) or not isinstance(reply.get("match"), dict)
                or reply.get("result") != "running"):
            raise RuntimeError("Invalid native match")
        if self.reusable:
            self._check_state(reply, 0, 0, 0)
        self.match = reply["match"]
        if self._seat is None:
            if (self.match["difficulty"] != 0 or self.match["ai_triggers"] <= 0
                    or self.match.get("self_play")):
                raise RuntimeError("Expected the built-in highest difficulty with active AI tables")
        elif not self.match.get("self_play") or self.match.get("seat") != self._seat:
            raise RuntimeError("Expected two human seats for self-play")
        self.state = reply
        self._new_episode()
        self._open = True

    def _new_episode(self):
        self._arsenal = None
        self._next_survey = 1
        self._yard_available = False
        self._miners = 0

    def _send(self, message):
        # Once data is sent, a late or malformed reply cannot be paired with
        # another command. Only restore state after validating the response.
        self.state = None
        if self.link.proc.stdin.write(message) != len(message):
            raise RuntimeError("Incomplete command")

    def _request(self, message):
        self._send(message)
        reply = self.link.receive()
        if not isinstance(reply, dict):
            raise RuntimeError("Invalid engine response")
        return reply

    def _accept_reset(self, seed, reply):
        if not isinstance(reply, dict) or reply.get("seed") != seed or reply.get("result") != "running":
            raise RuntimeError("Invalid native reset response")
        self._check_state(reply, 0, 0, 0)
        self.match = dict(self.match, seed=seed)
        del reply["seed"]
        reply["match"] = self.match
        self._new_episode()
        self.state = reply
        return reply

    def reset(self, *, seed=None):
        """Start another episode on this map in the same process, even after victory/defeat."""
        if not self.reusable or not self.state:
            raise RuntimeError("Open an active Battle with reusable=True to reset")
        if seed is None:
            seed = self.match["seed"]
        number(seed, 0, 2**31 - 1, "seed")
        state = self._accept_reset(seed, self._request(f"reset {seed}\n".encode("ascii")))
        if self._log:
            self._log.start((self,))
        return state

    def world(self, *, terrain=False):
        """Opt-in training labels, never merged into the player's observation."""
        if not self.labels:
            raise PermissionError("Create the battle with labels=True to access world()")
        if not self.state or not self.reusable and self.state["result"] != "running":
            raise RuntimeError("No active match")
        current = self.state
        data = self._request(b"world terrain\n" if terrain else b"world\n")
        if data.get("frame") != current["frame"] or not isinstance(data.get("objects"), list):
            raise RuntimeError("Inconsistent world response")
        self.state = current
        return data

    def validate(self, actions):
        """Test each command independently at the current frame without queuing it."""
        if not self.state or self.state["result"] != "running":
            raise RuntimeError("No active match")
        commands = [encode(action) for action in actions]
        accepted = []
        for start in range(0, len(commands), PROBE_BATCH):
            batch = commands[start:start + PROBE_BATCH]
            current = self.state
            reply = self._request(("validate\t" + "\t".join(batch) + "\n").encode("ascii"))
            errors = reply.get("orders")
            if (not isinstance(errors, list) or len(errors) != len(batch)
                    or any(x is not None and not isinstance(x, str) for x in errors)):
                raise RuntimeError("Inconsistent order check")
            accepted.extend(x is None for x in errors)
            self.state = current
        return accepted

    def screen(self):
        """Return the player's 800x600 RGB565LE display, or None before play and at termination."""
        if not self.link.screens:
            raise RuntimeError("Create the battle with screens=True")
        if not self.state:
            raise RuntimeError("No active match")
        if self.state["result"] != "running" or self.state["frame"] == 0:
            return None
        current = self.state
        if self._request(b"screen\n").get("rgb565le") != 960000:
            raise RuntimeError("Expected an 800x600 game screen")
        pixels = self.link.read_screen()
        self.state = current
        return pixels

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

    def _prepare_step(self, actions, ticks):
        if not self.state or self.state["result"] != "running":
            raise RuntimeError("No active match")
        fields = ["step " + str(number(ticks, 1, 4096, "ticks"))]
        for action in actions:
            if len(fields) > 64:
                raise ValueError("Up to 64 orders per step")
            fields.append(encode(action))
        message = ("\t".join(fields) + "\n").encode("ascii")
        return message, self.state["frame"], len(fields) - 1

    def step(self, actions=(), ticks=12):
        if self._log:
            actions = _batch(actions)
        message, previous, count = self._prepare_step(actions, ticks)
        state = self._accept_step(self._request(message), previous, count, ticks)
        if self._log:
            self._log.write((self,), (actions,), ticks, state["frame"] - previous)
        return state

    def _check_state(self, reply, previous, count, ticks):
        if (not isinstance(reply, dict) or not isinstance(reply.get("orders"), list) or len(reply["orders"]) != count
                or any(e is not None and not isinstance(e, str) for e in reply["orders"])
                or reply.get("result") not in ("running", "victory", "defeat", "draw", "aborted")
                or type(reply.get("frame")) is not int or reply["frame"] < previous
                or (reply["result"] == "running" and reply.get("frame") != previous + ticks)):
            raise RuntimeError("Inconsistent engine response")
        if self.reusable:
            if reply["result"] == "running":
                if not isinstance(reply.get("obs"), dict) or not isinstance(reply.get("production"), dict):
                    raise RuntimeError("Inconsistent engine response: missing player state")
            elif reply["result"] != "aborted" and ("obs" in reply or not isinstance(reply.get("report"), dict)):
                raise RuntimeError("Inconsistent engine response: invalid terminal state")

    def _accept_step(self, reply, previous, count, ticks):
        self._check_state(reply, previous, count, ticks)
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
        self._stack.__exit__(*exc)


class BattlePair:
    """Two human seats, two private engines, one lockstep clock; no network lobby."""

    def __init__(self, game_dir, *, engine=ENGINE, seed=12345, swap=False, map_name=None,
                 player="Russians", enemy="Americans", fog=True, labels=False, screens=False,
                 record=None, record_world=False, record_screen=False):
        self._log = Recorder(record, labels=labels, record_world=record_world, record_screen=record_screen)
        if type(screens) is not bool:
            raise ValueError("screens must be a boolean")
        self._games = tuple(
            Battle(game_dir, engine=engine, seed=seed, swap=swap, map_name=map_name,
                   player=player, enemy=enemy, survey_ticks=0, reusable=True, fog=fog, labels=labels,
                   screens=screens or record_screen)
            for _ in range(2)
        )
        self._stack = None

    def __enter__(self):
        if self._stack is not None:
            raise RuntimeError("This BattlePair is already open")
        with ExitStack() as stack:
            if self._log:
                stack.enter_context(self._log)
            left, right = socket.socketpair(socket.AF_UNIX, socket.SOCK_STREAM)
            with left, right:
                # Both workers have to start before either can return frame 0.
                for i, (game, sock) in enumerate(zip(self._games, (left, right))):
                    game._seat = i
                    fd = sock.fileno()
                    game.link.args.extend(["--peer", str(i), str(fd)])
                    game.link.pipes = (fd,)
                    try:
                        stack.enter_context(game.link)
                    finally:
                        del game.link.args[-3:]
                        game.link.pipes = ()
            for game in self._games:
                game._initial()
            a, b = self.match
            if (a["map"] != b["map"] or a["player"] != b["enemy"] or b["player"] != a["enemy"]
                    or a["spawn"] != b["other_spawn"] or a["other_spawn"] != b["spawn"]
                    or a["seed"] != b["seed"] or a["fog"] != b["fog"]):
                raise RuntimeError("Inconsistent player assignments")
            if self._log:
                self._log.start(self._games)
            self._stack = stack.pop_all()
        return self

    def __exit__(self, *exc):
        if self._stack is not None:
            stack, self._stack = self._stack, None
            for game in self._games:
                game.state = None
                game._open = False
            stack.__exit__(*exc)

    def _check(self):
        if self._stack is None or any(not game.state for game in self._games):
            raise RuntimeError("No active pair")

    @property
    def match(self):
        return tuple(game.match for game in self._games)

    @property
    def state(self):
        return tuple(game.state for game in self._games)

    @property
    def arsenal(self):
        self._check()
        return self._games[0].arsenal

    def world(self, *, terrain=False, seat=0):
        self._check()
        return self._games[number(seat, 0, 1, "seat")].world(terrain=terrain)

    def survey(self, *, seat=0):
        self._check()
        return self._games[number(seat, 0, 1, "seat")].survey()

    def screen(self, *, seat=0):
        self._check()
        return self._games[number(seat, 0, 1, "seat")].screen()

    def validate(self, actions, *, seat=0):
        self._check()
        return self._games[number(seat, 0, 1, "seat")].validate(actions)

    def _exchange(self, messages, accept):
        # A partial write, malformed response or sync failure invalidates BOTH
        # seats. Never silently retry an action on an unknown simulation tick.
        try:
            for game, message in zip(self._games, messages):
                game._send(message)
            for i, game in enumerate(self._games):
                accept(i, game, game.link.receive())
            a, b = self.state
            results = (a["result"], b["result"])
            if (a["frame"] != b["frame"] or results not in (
                    ("running", "running"), ("victory", "defeat"), ("defeat", "victory"),
                    ("draw", "draw"), ("aborted", "aborted"))):
                raise RuntimeError("Inconsistent peer frames or results")
            return a, b
        except BaseException:
            for game in self._games:
                game.state = None
            raise

    def reset(self, *, seed=None):
        self._check()
        if seed is None:
            seed = self.match[0]["seed"]
        number(seed, 0, 2**31 - 1, "seed")
        states = self._exchange([f"reset {seed}\n".encode("ascii")] * 2,
                                lambda _, game, reply: game._accept_reset(seed, reply))
        if self._log:
            self._log.start(self._games)
        return states

    def step(self, red=(), blue=(), *, ticks=12):
        self._check()
        # Reject malformed input from either player before touching the pipes.
        if self._log:
            red, blue = _batch(red), _batch(blue)
        requests = [g._prepare_step(a, ticks) for g, a in zip(self._games, (red, blue))]
        states = self._exchange([r[0] for r in requests],
                                lambda i, g, r: g._accept_step(r, requests[i][1], requests[i][2], ticks))
        if self._log:
            self._log.write(self._games, (red, blue), ticks, states[0]["frame"] - requests[0][1])
        return states
