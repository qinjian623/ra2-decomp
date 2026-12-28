# SPDX-License-Identifier: GPL-3.0-or-later
"""Synchronous, offline Python client for the two-player Linux ground exercise.

The player sees only the local seat. The optional world() method is for labels,
never part of reset(), observe(), step() or info. No Python packages required.
"""
import json
import os
from pathlib import Path
import select
import socket
import subprocess
import sys
from tempfile import TemporaryDirectory
from time import monotonic

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
COMMANDS = {
    "deploy": (), "harvest": (), "order": (str,), "suspend": (str,), "cancel": (str,),
    "place": (int, int), "move": (int, int, int), "attack_move": (int, int, int),
    "attack": (int, int), "guard": (int,), "stop": (int,),
}


def _number(value, minimum, maximum, name):
    if type(value) is not int or not minimum <= value <= maximum:
        raise ValueError(f"{name} must be an integer from {minimum} to {maximum}")
    return value


def _encode(action):
    if not isinstance(action, (list, tuple)) or not action or not isinstance(action[0], str):
        raise ValueError("Expected a command tuple such as ('move', uid, x, y)")
    cmd, *args = action
    fields = COMMANDS.get(cmd)
    if fields is None or len(args) != len(fields):
        raise ValueError(f"Unknown command or wrong argument count: {cmd!r}")
    for value, kind in zip(args, fields):
        if kind is int:
            _number(value, 0, 2**31 - 1, cmd)
        elif type(value) is not str or not value.isascii() or not value.isalpha() or len(value) > 32:
            raise ValueError("Expected a product name")
    return " ".join(map(str, action))


class Arena:
    """One private native engine per instance. Use as a context manager.

    reset(seed=...) returns (observation, info). A batch passed to step() is
    queued in order at the current frame. Invalid in-game orders fail individually
    and still consume the requested ticks. Syntax errors fail before submission.
    """
    def __init__(self, *, exe=None, library_path=None, credits=5000, difficulty="hard",
                 starting_units=4, max_frames=2400, labels=False, timeout=30, _pair=None):
        if credits not in (5000, 10000, 15000, 20000, 30000, 50000) or type(credits) is not int:
            raise ValueError("Unsupported starting credits")
        if difficulty not in ("easy", "normal", "hard"):
            raise ValueError("Expected easy, normal or hard")
        _number(starting_units, 0, 10, "starting_units")
        self.max_frames = _number(max_frames, 1, 10_000_000, "max_frames")
        self.timeout = _number(timeout, 1, 3600, "timeout")
        if type(labels) is not bool:
            raise ValueError("labels must be a bool")
        self._labels = labels
        self._proc = None
        self._active = False
        self._frame = None
        self._buffer = bytearray()
        self.geometry = None
        bundled = ROOT / "build/linux-deps/multilib/usr/lib32"
        if exe is None and library_path is None and (bundled / "ld-linux.so.2").is_file():
            library_path = bundled
        binary = (Path(exe) if exe is not None else ROOT / "build/game32/ra2_bootstrap_test").resolve(strict=True)
        command = [binary, "--bot-labels" if labels else "--bot"]
        descriptors = ()
        if _pair is not None:
            seat, link, seed = _pair
            descriptors = (link.fileno(),)
            command = [binary, "--bot-pair-labels" if labels else "--bot-pair",
                       str(seat), str(link.fileno()), str(seed)]
        if library_path is not None:
            libs = Path(library_path).resolve(strict=True)
            command[:0] = [libs / "ld-linux.so.2", "--inhibit-rpath", "", "--library-path", libs]
        self._tmp = TemporaryDirectory(prefix="ra2-episode-")
        private = self._tmp.name
        env = dict(PATH="/usr/bin:/bin", LANG="C.UTF-8", HOME=private,
                   XDG_CONFIG_HOME=private, XDG_CACHE_HOME=private, XDG_DATA_HOME=private,
                   SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy",
                   RA2_CONFIG_READONLY="1")
        try:
            subprocess.run([sys.executable, "-I", "-B", HERE / "fixtures.py", str(credits),
                            difficulty, str(starting_units)], check=True, cwd=private, env=env,
                           timeout=self.timeout)
            self._proc = subprocess.Popen(command, cwd=private, env=env, pass_fds=descriptors,
                                          stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        except BaseException:
            self.close()
            raise

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc, tb):
        self.close()

    def close(self):
        """Close the worker and remove only this episode's private files."""
        proc, self._proc = self._proc, None
        self._active = False
        try:
            if proc is not None:
                try:
                    proc.stdin.close()
                except BrokenPipeError:
                    pass
                try:
                    proc.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()
                proc.stdout.close()
        finally:
            self._tmp.cleanup()

    def _read(self):
        # Engine diagnostics share stdout. Never expose them to the policy.
        deadline = monotonic() + self.timeout
        stream = self._proc.stdout
        while True:
            split = self._buffer.find(b"\n")
            if split >= 0:
                line = self._buffer[:split]
                del self._buffer[:split+1]
                if line.startswith(b"@RA2 "):
                    return json.loads(line[5:])
                continue
            remaining = deadline - monotonic()
            if remaining <= 0 or not select.select([stream], [], [], remaining)[0]:
                raise TimeoutError("No reply from the RA2 worker")
            chunk = os.read(stream.fileno(), 65536)
            if not chunk:
                raise BrokenPipeError(f"RA2 worker stopped (exit {self._proc.poll()})")
            self._buffer.extend(chunk)

    def _send(self, command):
        if self._proc is None:
            raise RuntimeError("Arena is closed")
        self._proc.stdin.write((command + "\n").encode("ascii"))
        self._proc.stdin.flush()

    def _receive(self):
        reply = self._read()
        if "error" in reply:
            raise RuntimeError(reply["error"])
        return reply

    def _request(self, command):
        try:
            self._send(command)
            return self._receive()
        except (TimeoutError, OSError, ValueError):
            self.close()  # A timed-out reply cannot satisfy a subsequent request.
            raise

    def _sample(self, data):
        obs = data["obs"]
        obs["production"] = data["production"]
        self._frame = obs["frame"]
        info = {"result": data["result"], "advanced": data["advanced"],
                "orders": [{"queued": err is None, "error": err} for err in data["orders"]]}
        if "geometry" in data:
            self.geometry = data["geometry"]
        return obs, info

    def reset(self, *, seed=12345):
        """Reload the generated scenario. All unit and contact tokens are episode-local."""
        _number(seed, 0, 2**31 - 1, "seed")
        state, info = self._sample(self._request(f"reset {seed}"))
        self._active = True
        return state, info

    def observe(self):
        """Current filtered player state, without advancing the game."""
        return self._sample(self._request("observe"))[0]

    def world(self, *, terrain=False):
        """Privileged ground-truth labels. Requires labels=True at worker startup."""
        if not self._labels:
            raise PermissionError("Start a separate labelled episode with labels=True")
        return self._request("world terrain" if terrain else "world")

    def step(self, actions=(), *, ticks=8):
        """Return (obs, reward, terminated, truncated, info), without an automatic reset."""
        return self._finish(self._request(self._batch(actions, ticks)))

    def _batch(self, actions, ticks):
        if not self._active:
            raise RuntimeError("Call reset() to start a new episode")
        _number(ticks, 1, 4096, "ticks")
        if not isinstance(actions, (list, tuple)) or len(actions) > 64:
            raise ValueError("Expected a list of at most 64 commands")
        n = min(ticks, self.max_frames - self._frame)
        return "\t".join([f"step {n}", *(_encode(a) for a in actions)])

    def _finish(self, data):
        state, info = self._sample(data)
        result = info["result"]
        terminated = result in ("victory", "defeat", "draw")
        truncated = not terminated and (result == "aborted" or self._frame >= self.max_frames)
        if truncated and result == "running":
            info["result"] = "time_limit"
        self._active = not (terminated or truncated)
        reward = {"victory": 1.0, "defeat": -1.0}.get(result, 0.0)
        return state, reward, terminated, truncated, info


class Duel:
    """Two local scripts, two private engine processes, one lockstep game.

    Only send each bot its own observation, receipts and reward. Both command
    batches are validated before either process advances. A reset recreates
    both missions while keeping the two engine processes open.
    """
    def __init__(self, *, exe=None, library_path=None, credits=5000, starting_units=4,
                 max_frames=4800, labels=False, timeout=30):
        self._options = dict(exe=exe, library_path=library_path, credits=credits,
                             starting_units=starting_units, max_frames=max_frames,
                             labels=labels, timeout=timeout)
        self._workers = []
        self.geometry = None

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc, tb):
        self.close()

    def close(self):
        while self._workers:
            self._workers.pop().close()

    def _both(self, messages):
        if not self._workers:
            raise RuntimeError("Call reset() before using the duel")
        try:
            for worker, message in zip(self._workers, messages):
                worker._send(message)
            return [w._receive() for w in self._workers]
        except BaseException:
            self.close()
            raise

    def reset(self, *, seed=12345):
        """Return (observations, infos), each a pair indexed by seat 0 or 1."""
        _number(seed, 0, 2**31 - 1, "seed")
        try:
            if not self._workers:
                a, b = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
                with a, b:
                    for side, link in enumerate((a, b)):
                        self._workers.append(Arena(_pair=(side, link, seed), **self._options))
            data = self._both([f"reset {seed}"] * 2)
            samples = [w._sample(d) for w, d in zip(self._workers, data)]
            self.geometry = self._workers[0].geometry
            if self.geometry != self._workers[1].geometry:
                raise RuntimeError("Inconsistent duel geometry")
            for worker in self._workers:
                worker._active = True
            return tuple(zip(*samples))
        except BaseException:
            self.close()
            raise

    def world(self, *, seat=0, terrain=False):
        """For debugging only. Contact flags in the labels depend on seat."""
        if not self._workers:
            raise RuntimeError("Call reset() before using the duel")
        worker = self._workers[_number(seat, 0, 1, "seat")]
        if not worker._labels:
            raise PermissionError("Start a separate labelled duel with labels=True")
        try:
            return worker.world(terrain=terrain)
        except BaseException:
            self.close()
            raise

    def observe(self):
        return tuple(w._sample(d)[0] for w, d in zip(self._workers, self._both(["observe"] * 2)))

    def step(self, red=(), blue=(), *, ticks=8):
        """Return (observations, rewards, terminated, truncated, infos).

        Observations, rewards and infos are pairs. The two end flags are
        common to both seats. A broken or diverged pair raises an error.
        """
        messages = [w._batch(commands, ticks) for w, commands in zip(self._workers, (red, blue))]
        data = self._both(messages)
        transitions = [w._finish(d) for w, d in zip(self._workers, data)]
        states, rewards, ends, limits, infos = zip(*transitions)
        if (ends[0] != ends[1] or limits[0] != limits[1] or sum(rewards) != 0 or
                (not any(rewards) and infos[0]["result"] != infos[1]["result"]) or
                states[0]["frame"] != states[1]["frame"] or infos[0]["advanced"] != infos[1]["advanced"]):
            self.close()
            raise RuntimeError("Duel engines disagree on frame or result")
        return states, rewards, ends[0], limits[0], infos
