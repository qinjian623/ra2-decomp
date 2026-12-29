# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the live log and the offline replay without a game or browser."""
from contextlib import closing
from http.client import HTTPConnection
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from threading import Thread
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from linux.ai.skirmish.watch import Journal, export, viewer  # noqa: E402


def record(frame=0, **kwargs):
    return dict(format="ra2.battle.v1", episode=1, frame=frame, players=[
        {"state": {"frame": frame, "obs": {}}, "actions": []}
    ], **kwargs)


class WatchTests(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name) / "比赛 1.jsonl"
        self.path.touch()

    def append(self, row):
        with self.path.open("a", encoding="utf-8") as log:
            print(json.dumps(row, ensure_ascii=False), file=log)

    def test_live_writes_and_random_access(self):
        with closing(Journal(self.path)) as log:
            self.assertEqual(log.index(), {"count": 0, "name": self.path.name})
            self.append(record(0))
            half = json.dumps(record(12))
            with self.path.open("a", encoding="utf-8") as writer:
                writer.write(half[:16])
                writer.flush()
                self.assertEqual(log.index()["count"], 1)
                with self.assertRaises(IndexError):
                    log.frame(1)
                writer.write(half[16:] + "\n")
                writer.flush()
                self.assertEqual(log.frame(1), record(12))
                self.assertEqual(log.frame(0), record(0))
            with self.assertRaises(IndexError):
                log.frame(-1)
            self.path.write_bytes(b"")
            with self.assertRaisesRegex(ValueError, "truncated"):
                log.index()

    def test_legacy_receipts_and_surveys_only_look_back(self):
        order = [["move", 42, 16, 11]]
        for i in range(5):
            state = dict(frame=i*12, obs={}, result="running", orders=[None] if i == 1 else [])
            if i == 0:
                state["match"] = {"map": "A"}
            if i in (1, 3):
                state["survey"] = {"ore": [[i, 3, 4, 0]]}
            self.append(dict(state=state, actions=order if i == 0 else [], ticks=0 if i == 4 else 12))
        with closing(Journal(self.path)) as log:
            self.assertTrue(log.frame(4)["truncated"])
            self.assertEqual(log.frame(4)["players"][0]["state"]["survey_frame"], 36)
            current = log.frame(2)["players"][0]["state"]
            self.assertEqual(current["survey_frame"], 12)
            self.assertEqual(current["survey"]["ore"][0][0], 1)
            got = log.frame(1)
            self.assertEqual((got["advanced"], got["requested"]), (12, 12))
            seat = got["players"][0]
            self.assertEqual(seat["actions"], order)
            self.assertEqual(seat["match"]["map"], "A")
            self.assertEqual(seat["state"]["orders"], [None])
            first = log.frame(0)["players"][0]
            self.assertNotIn("survey", first["state"])
            self.assertEqual(first["actions"], [])
            self.assertIsNone(got["world"])

    def test_export_snapshot_and_escaping(self):
        target = self.path.with_suffix(".html")
        with self.assertRaises(ValueError):
            export(self.path, target)
        self.assertFalse(target.exists())
        trap = '</script><img src=x onerror="bad()">'
        self.append(record(0, note=trap))
        with self.path.open("ab") as f:
            f.write(b'{"episode":')
        export(self.path, target)
        page = target.read_text(encoding="utf-8")
        self.assertIn('id="archive-index"', page)
        self.assertNotIn('id="archive-1"', page)
        self.assertNotIn(trap, page)
        data = page.split('id="archive-0">')[1].split("</script>")[0]
        self.assertEqual(json.loads(data)["note"], trap)
        with self.assertRaises(FileExistsError):
            export(self.path, target)
        with self.assertRaises(ValueError):
            export(self.path, target.with_suffix(".txt"))

    def test_reject_non_battle_log(self):
        for row in ({"result": "draw"}, [], {"players": [], "format": "ra2.battle.v1"},
                    record(12) | {"frame": 24}, record() | {"players": [None]}):
            self.path.write_text(json.dumps(row) + "\n", encoding="utf-8")
            with closing(Journal(self.path)) as log, self.assertRaises(ValueError):
                log.frame(0)
            with self.assertRaises(ValueError):
                export(self.path, self.path.with_suffix(".html"))

    def test_serves_only_the_chosen_log(self):
        self.append(record())
        with viewer(self.path) as server:
            self.assertEqual(server.server_address[0], "127.0.0.1")
            thread = Thread(target=server.serve_forever, args=(0.02,), daemon=True)
            thread.start()

            def get(path, expect, *, method="GET", **headers):
                with closing(HTTPConnection(*server.server_address, timeout=5)) as conn:
                    conn.request(method, path, headers=headers)
                    res = conn.getresponse()
                    self.assertEqual(res.status, expect)
                    if expect == 200:
                        self.assertEqual(res.getheader("Cache-Control"), "no-store")
                        self.assertIn("frame-ancestors 'none'", res.getheader("Content-Security-Policy"))
                    return res.read()

            try:
                self.assertIn(b'id="map"', get("/", 200))
                self.assertEqual(json.loads(get("/index.json", 200))["count"], 1)
                self.assertEqual(json.loads(get("/frame/0", 200)), record())
                get("/frame/1", 404)
                self.append(record(12))
                self.assertEqual(json.loads(get("/frame/1", 200)), record(12))
                get("/../index.json", 404)
                get("/index.json", 403, Host="example.invalid")
                get("/frame/0", 403, **{"Sec-Fetch-Site": "cross-site"})
                get("/frame/0", 501, method="POST")
                self.append({"not": "battle"})
                get("/frame/2", 422)
            finally:
                server.shutdown()
                thread.join(5)
                self.assertFalse(thread.is_alive())


if __name__ == "__main__":
    unittest.main()
