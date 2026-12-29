# SPDX-License-Identifier: GPL-3.0-or-later
"""Read-only local viewer for live or completed Battle JSONL logs."""
import argparse
from array import array
from bisect import bisect_right
from contextlib import closing, contextmanager
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from importlib.resources import files
import json
import os
from pathlib import Path
import re
from tempfile import TemporaryDirectory
from threading import Lock
from urllib.parse import urlsplit
import webbrowser


class Journal:
    """Keep offsets, not entire matches. Only expose newline-terminated records."""

    def __init__(self, path):
        self.path = Path(path)
        if not self.path.is_file():
            raise ValueError("Expected a Battle JSONL file")
        self._file = self.path.open("rb")
        self._lock = Lock()
        self._offsets = array("Q", [0])
        self._surveys = array("Q")
        self._match = None

    def close(self):
        self._file.close()

    def _scan(self):
        size = os.fstat(self._file.fileno()).st_size
        if size < self._offsets[-1]:
            raise ValueError("The recording was truncated")
        self._file.seek(self._offsets[-1])
        while self._file.tell() < size:
            line = self._file.readline(min(16 * 1024**2 + 1, size - self._file.tell()))
            if len(line) > 16 * 1024**2:
                raise ValueError("Recording row too large")
            if not line.endswith(b"\n"):
                break
            # Older --record streams only include a survey on some ticks.
            # Keep row numbers for backward lookup, never copy a later view.
            if b'"survey"' in line:
                self._surveys.append(len(self._offsets) - 1)
            self._offsets.append(self._file.tell())

    def index(self):
        with self._lock:
            self._scan()
            return {"name": self.path.name, "count": len(self._offsets) - 1}

    def _read(self, i):
        self._file.seek(self._offsets[i])
        row = json.loads(self._file.read(self._offsets[i+1] - self._offsets[i]))
        if not isinstance(row, dict):
            raise ValueError("Expected a JSON object")
        return row

    def frame(self, i):
        with self._lock:
            self._scan()
            if i < 0 or i + 1 >= len(self._offsets):
                raise IndexError("No such record")
            row = self._read(i)
            if row.get("format") == "ra2.battle.v1":
                if not isinstance(row.get("players"), list) or len(row["players"]) not in (1, 2):
                    raise ValueError("Invalid player count")
                if type(row.get("frame")) is not int or any(
                    not isinstance(p, dict) or not isinstance(p.get("state"), dict) or
                    p["state"].get("frame") != row["frame"] for p in row["players"]
                ):
                    raise ValueError("Missing or mismatched player snapshot")
                return row
            # The original --record log stores a command one row *before*
            # its receipt. Never forward a later survey into an earlier view.
            if not isinstance(row.get("state"), dict) or "ticks" not in row or "actions" not in row:
                raise ValueError("Expected a Battle step log, not a series summary")
            if self._match is None:
                first = self._read(0).get("state")
                if not isinstance(first, dict) or not isinstance(first.get("match"), dict):
                    raise ValueError("Missing initial Battle match")
                self._match = first["match"]
            state = row["state"]
            if "survey" not in state and "obs" in state:
                end = bisect_right(self._surveys, i)
                if end:
                    past = self._read(self._surveys[end - 1]).get("state")
                    if isinstance(past, dict) and "survey" in past:
                        state.update(survey=past["survey"], survey_frame=past["frame"])
            previous = self._read(i - 1) if i else {}
            if i and not isinstance(previous.get("state"), dict):
                raise ValueError("Invalid previous player snapshot")
            terminated = state["result"] in ("defeat", "victory", "draw", "aborted")
            p = dict(match=self._match, state=state, actions=previous.get("actions", []),
                     action=None, reward=None, invalid_action=False)
            if "screen_jpeg" in row:
                p["screen_jpeg"] = row["screen_jpeg"]
            return dict(episode=1, frame=state["frame"], terminated=terminated,
                        truncated=state["result"] == "running" and row["ticks"] == 0,
                        requested=previous.get("ticks", 0),
                        advanced=state["frame"] - previous.get("state", {}).get("frame", 0),
                        players=[p], world=row.get("world"))


def export(path, destination):
    """Freeze complete rows in a standalone replay, without network dependencies."""
    destination = Path(destination).absolute()
    if destination.suffix.lower() != ".html":
        raise ValueError("Use an .html filename")
    if destination.exists() or destination.is_symlink():
        raise FileExistsError(destination)
    page = files(__package__).joinpath("watch.html").read_text(encoding="utf-8")
    before, after = page.split("<!-- battle:archive -->")
    with closing(Journal(path)) as journal, TemporaryDirectory(dir=destination.parent) as tmp:
        index = journal.index()
        if not index["count"]:
            raise ValueError("No complete records")
        temp = Path(tmp) / "watch.html"
        with temp.open("x", encoding="utf-8") as f:
            def embed(key, data):
                # A name or label in a log must not be able to close the script.
                text = json.dumps(data, ensure_ascii=False, allow_nan=False, separators=(",", ":"))
                text = text.replace("<", "\\u003c")
                f.write(f'<script type="application/json" id="archive-{key}">{text}</script>\n')

            f.write(before)
            embed("index", index)
            for i in range(index["count"]):
                embed(i, journal.frame(i))
            f.write(after)
        os.link(temp, destination)


@contextmanager
def viewer(path, port=0):
    """Bind only to loopback and serve just the selected file, even while it grows."""
    page = files(__package__).joinpath("watch.html").read_bytes()
    journal = Journal(path)

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def do_GET(self):
            port = self.server.server_port
            if (self.headers.get("Host") not in {f"127.0.0.1:{port}", f"localhost:{port}"}
                    or self.headers.get("Sec-Fetch-Site") not in (None, "none", "same-origin")):
                self.send_error(403)
                return
            path = urlsplit(self.path).path
            try:
                if path == "/":
                    body = page
                else:
                    match = re.fullmatch(r"/frame/([0-9]{1,15})", path)
                    if path == "/index.json":
                        result = journal.index()
                    elif match:
                        result = journal.frame(int(match[1]))
                    else:
                        self.send_error(404)
                        return
                    body = json.dumps(result, ensure_ascii=False, allow_nan=False,
                                      separators=(",", ":")).encode("utf-8")
            except IndexError:
                self.send_error(404)
                return
            except (TypeError, KeyError, ValueError, OSError):
                self.send_error(422, "Invalid Battle record")
                return
            self.send_response(200)
            self.send_header("Content-Type", ("text/html" if path == "/" else "application/json") + "; charset=utf-8")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("X-Content-Type-Options", "nosniff")
            self.send_header("Content-Security-Policy",
                             "default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; "
                             "connect-src 'self'; img-src data:; frame-ancestors 'none'; base-uri 'none'")
            self.end_headers()
            try:
                self.wfile.write(body)
            except (BrokenPipeError, ConnectionResetError):
                pass  # Scrubbing the timeline cancels superseded requests.

    try:
        with ThreadingHTTPServer(("127.0.0.1", port), Handler) as server:
            yield server
    finally:
        journal.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path, help="Live or completed --record or RL record JSONL")
    parser.add_argument("--port", type=int, default=0, help="Loopback port (default: pick a free port)")
    parser.add_argument("--open", action="store_true", help="Open the local page in your browser")
    parser.add_argument("--export", type=Path, help="Write a standalone HTML replay, then exit")
    args = parser.parse_args()
    if not 0 <= args.port <= 65535:
        parser.error("Port must be 0..65535")
    try:
        if args.export is not None:
            export(args.log, args.export)
            print(args.export)
            if args.open:
                webbrowser.open(args.export.absolute().as_uri())
            return
        with viewer(args.log, args.port) as server:
            url = f"http://127.0.0.1:{server.server_port}/"
            print(url, flush=True)
            if args.open:
                webbrowser.open(url)
            server.serve_forever()
    except (OSError, ValueError, TypeError, KeyError) as exc:
        parser.error(str(exc))
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
