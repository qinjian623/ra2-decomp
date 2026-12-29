# SPDX-License-Identifier: GPL-3.0-or-later
"""One isolated Linux game process per match. No external Python packages."""
import json
import os
from pathlib import Path
import select
import subprocess
from time import monotonic

# A moved Linux package needs its bundled loader rather than the build
# machine's absolute ELF interpreter. The launcher also works in the checkout.
ENGINE = Path(__file__).resolve().parents[3] / "linux/toolchain/run.sh"
_PREFIX = b"@SKIRMISH "
_ARITY = {"move": (3,), "attack_move": (3,), "attack": (2,), "stop": (1,),
          "deploy": (1,), "place": (0, 2), "produce": (1,)}


def number(value, low, high, field):
    if type(value) is not int or not low <= value <= high:
        raise ValueError(f"{field} must be an integer between {low} and {high}")
    return value


def encode(action):
    if not isinstance(action, (tuple, list)) or not action or type(action[0]) is not str:
        raise ValueError('Expected an action like ("move", 4, 35, 79)')
    name, *args = action
    if len(args) not in _ARITY.get(name, ()):
        raise ValueError(f"Invalid action or argument count: {name!r}")
    if name == "produce":
        item = args[0]
        if (type(item) is not str or not 0 < len(item) <= 32 or not item.isascii()
                or not all(c.isalnum() or c in "_-" for c in item)):
            raise ValueError("Expected a rules identifier like NAPOWR")
    else:
        for n in args:
            number(n, 0, 2**31 - 1, name)
    return " ".join(map(str, action))


class _Process:
    def __init__(self, engine, directory, args, capture_fd=None):
        self.args = [Path(engine).resolve(), "--game-dir", Path(directory).resolve(), "--bot-skirmish", *args]
        self.pipes = ()
        if capture_fd is not None:
            self.args.extend(["--capture-fd", str(capture_fd)])
            self.pipes = (capture_fd,)
        self.tail = bytearray()
        self.data = bytearray()

    def __enter__(self):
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


class Battle:
    """Use with a context manager. Read state, then submit a batch and advance."""

    def __init__(self, game_dir, *, engine=ENGINE, seed=12345, swap=False, map_name=None, capture_fd=None):
        args = ["--seed", str(number(seed, 0, 2**31 - 1, "seed"))]
        if swap:
            args.append("--swap")
        if map_name:
            args.extend(["--map", map_name])
        self.link = _Process(engine, game_dir, args, capture_fd)
        self.state = None

    def __enter__(self):
        self.link.__enter__()
        try:
            self.state = self.link.receive()
            self.match = self.state["match"]
            if self.match["difficulty"] != 0 or self.match["ai_triggers"] <= 0:
                raise RuntimeError("Expected the built-in highest difficulty with active AI tables")
            return self
        except BaseException as exc:
            self.link.__exit__(type(exc), exc, exc.__traceback__)
            raise

    def step(self, actions=(), ticks=12):
        if not self.state or self.state["result"] != "running":
            raise RuntimeError("No active match")
        fields = ["step " + str(number(ticks, 1, 4096, "ticks"))]
        for action in actions:
            if len(fields) > 64:
                raise ValueError("Up to 64 orders per step")
            fields.append(encode(action))
        message = ("\t".join(fields) + "\n").encode("ascii")
        written = self.link.proc.stdin.write(message)
        if written != len(message):
            raise RuntimeError("Incomplete command")
        previous = self.state["frame"]
        self.state = self.link.receive()
        if len(self.state["orders"]) != len(fields) - 1 or (
                self.state["result"] == "running" and self.state["frame"] != previous + ticks):
            raise RuntimeError("Inconsistent engine response")
        return self.state

    def __exit__(self, *exc):
        self.state = None
        self.link.__exit__(*exc)
