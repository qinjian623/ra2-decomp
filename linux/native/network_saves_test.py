#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Test the local F6 network save index without starting the engine or opening a socket."""
from contextlib import redirect_stderr, redirect_stdout
from datetime import datetime
from io import BytesIO, StringIO, TextIOWrapper
import errno
import json
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import patch
from zipfile import BadZipFile, ZipFile

sys.dont_write_bytecode = True
import network_saves  # noqa: E402
import trial_record  # noqa: E402
import trial_saves  # noqa: E402
import trial_store  # noqa: E402


def options(**values):
    defaults = dict.fromkeys("""
        host join skirmish production naval flight example sample_campaign export_campaign
        export_scenario base_battle air_support naval_support strait redeploy build_off_ally destroy_all
        crates shields defenses engineers engine_sidebar shroud fog credits starting_units
        difficulty side teams port serial seat starts resume record_file replay_file scenario
        campaign use_host_rules battlefield
    """.split())
    defaults.update(players=2, computers=0)
    defaults.update(values)
    return SimpleNamespace(**defaults)


def listed():
    with TextIOWrapper(BytesIO(), encoding="utf-8") as output, redirect_stdout(output):
        network_saves.list_saves()
        return [line.split("\t") for line in output.buffer.getvalue().decode("utf-8").splitlines()]


def restore(path, **kwargs):
    args = options(load_network_save=path.stem, **kwargs)
    network_saves.restore(args)
    network_saves.check_map(args, Path.cwd())
    return args


class NetworkSaves(unittest.TestCase):
    def setUp(self):
        folder = TemporaryDirectory(prefix="ra2 network saves ")
        self.addCleanup(folder.cleanup)
        self.addCleanup(os.chdir, Path.cwd())
        os.chdir(folder.name)
        env = patch.dict(os.environ, clear=True, XDG_DATA_HOME=str(Path.cwd() / "data"),
                         RA2_IPX_PEERS="192.0.2.1", RA2_COM2="/dev/example")
        env.start()
        self.addCleanup(env.stop)
        for name in ("mission.map", "rulesmd.ini", "artmd.ini", "TemperatMD.ini"):
            Path(name).write_bytes(name.encode())

    def save(self, frame, seat=1, legacy=False, **settings):
        args = options(**settings)
        base = trial_store.slot(trial_record.kind(args))
        os.environ.update(RA2_TRIAL_PLAYERS=str(args.players), RA2_TRIAL_SEAT=str(seat),
                          RA2_TRIAL_COMPUTERS=str(args.computers), RA2_TRIAL_SERIAL="1" if args.serial else "0",
                          RA2_TRIAL_NETWORK_PROFILE="" if legacy else trial_saves.encode(args))
        trial_store.SCRATCH.write_bytes(bytes([frame]) * 2048)
        with redirect_stdout(StringIO()):
            for step, stamp in (("stage", f"{frame}-12345-3"), ("publish", ""), ("finish", "")):
                self.assertEqual(trial_store.lan_command("lan-" + step, base, stamp), 0)
        path = trial_store.lan_slot(base)
        os.utime(path, (1600000000, 1600000000 + frame))
        return path

    def read(self, frame):
        trial_store.SCRATCH.unlink(missing_ok=True)
        with redirect_stdout(StringIO()) as output:
            self.assertEqual(trial_store.lan_command("lan-read", trial_store.slot("solo"), ""), 0)
        self.assertEqual(output.getvalue(), f"{frame}-12345-3\n")
        self.assertEqual(trial_store.SCRATCH.read_bytes(), bytes([frame]) * 2048)

    def test_transports(self):
        self.assertEqual(listed(), [])
        self.assertFalse(trial_store.directory().exists())
        udp = self.save(12, seat=2, port=49321)
        cable = self.save(24, seat=2, serial="COM2")
        self.assertEqual(cable.name, "serial-" + udp.name)
        expected = []
        for path, frame, transport in ((cable, "24", "serial"), (udp, "12", "udp")):
            stamp = datetime.fromtimestamp(path.stat().st_mtime).strftime("%Y-%m-%d %H:%M")
            expected.append([stamp, "solo", "2", "2", "0", frame, transport, "-", path.stem])
            for private in (b"COM2", b"/dev/example", b"192.0.2.1", b"49321"):
                self.assertNotIn(private, path.read_bytes())
        self.assertEqual(listed(), expected)
        args = restore(cable, serial="COM4")
        self.assertTrue(args.join and args.resume and not args.host)
        self.assertEqual((args.seat, args.serial, args.difficulty), (None, "COM4", None))
        self.assertEqual(restore(udp, port=41000).port, 41000)
        self.read(24)
        os.environ["RA2_TRIAL_SERIAL"] = "0"
        self.read(12)
        with self.assertRaises(ValueError):
            restore(cable, port=41000)
        for conflict in (dict(serial="COM1"), dict(battlefield="other.map"), dict(computers=1),
                         dict(starts=[2, 1]), dict(seat=1), dict(ai_levels=["easy"]),
                         dict(campaign=""), dict(scenario="")):
            with self.subTest(conflict=conflict), self.assertRaises(ValueError):
                restore(udp, **conflict)

    def test_strait(self):
        rules = dict(base_battle=True, naval_support=True)
        lake = self.save(10, **rules)
        self.assertFalse(restore(lake).strait)
        # The generated map and rules, not a new slot naming convention,
        # distinguish the built-in strait from an existing lake game.
        Path("mission.map").write_bytes(b"strait")
        udp = self.save(11, strait=True, **rules)
        cable = self.save(12, strait=True, seat=2, serial="COM2", air_support=True, **rules)
        self.assertNotEqual(udp, lake)
        self.assertEqual([row[1:] for row in listed()], [
            ["airbase", "2", "2", "0", "12", "serial", "-", cable.stem],
            ["base", "1", "2", "0", "11", "udp", "-", udp.stem],
            ["base", "1", "2", "0", "10", "udp", "-", lake.stem]])
        for args, seat in ((restore(udp, port=41111), 1), (restore(cable, serial="COM1"), 2)):
            self.assertTrue(args.resume and args.strait and args.naval_support and args.base_battle)
            self.assertEqual((args.seat, args.host, args.join, args.air_support), (seat, seat == 1, seat == 2, seat == 2))
            self.assertEqual((args.players, args.computers, args.starts, args.battlefield), (2, 0, None, None))
        with self.assertRaisesRegex(ValueError, "--battlefield"):
            restore(udp, battlefield="other.map")
        with self.assertRaisesRegex(ValueError, "original map"):
            restore(lake)

    def test_river(self):
        for serial in (None, "COM2"):
            settings = dict(base_battle=True, engineers=True, tech_sites=True, river=True,
                            battlefield="/somewhere/RIVER.MAP", starts=[2, 1], starting_units=1,
                            serial=serial, seat=2 if serial else 1, air_support=bool(serial))
            self.save(12, **settings)
            latest = self.save(24, **settings)
            previous = latest.with_name("previous-" + latest.name)
            rows = [row for row in listed() if row[-1] in (previous.stem, latest.stem)]
            self.assertEqual([row[5:8] for row in rows], [
                [frame, "serial" if serial else "udp", "/river"] for frame in ("24", "12")])
            for path in (latest, previous):
                values = dict(serial="COM1") if serial else dict(port=41000)
                args = restore(path, **values)
                self.assertTrue(args.river and args.engineers and args.tech_sites and args.resume)
                self.assertEqual((args.starts, args.starting_units, args.battlefield), ([2, 1], 1, None))
                self.assertEqual(args.seat, settings["seat"])
                with self.assertRaisesRegex(ValueError, "--battlefield"):
                    restore(path, battlefield="wrong.map", **values)

    def test_previous_by_transport_and_seat(self):
        for serial in (None, "COM2"):
            args = dict(seat=2, serial=serial)
            current = self.save(12, **args)
            previous = current.with_name("previous-" + current.name)
            original = current.read_bytes()
            with patch.dict(os.environ, RA2_TRIAL_LAN_PREVIOUS="1"):
                self.assertEqual(trial_store.lan_command("lan-read", trial_store.slot("solo"), ""),
                                 trial_store.EMPTY)
            self.save(24, **args)
            self.assertEqual(previous.read_bytes(), original)
            self.assertEqual([row[5] for row in listed() if row[-1] == previous.stem], ["12"])
            loaded = restore(previous, serial="COM4" if serial else None, port=None if serial else 41000)
            self.assertTrue(loaded.join and loaded.resume and not loaded.host)
            self.read(24)
            with patch.dict(os.environ, RA2_TRIAL_LAN_PREVIOUS="1"):
                self.read(12)
                self.save(36, **args)  # F6 after loading a previous save still writes the current slot.
                self.read(24)
            self.read(36)
            current.unlink()
            with patch.dict(os.environ, RA2_TRIAL_LAN_PREVIOUS="1"):
                self.read(24)
        self.assertEqual(len(listed()), 2)

    def test_previous_settings(self):
        settings = dict(base_battle=True, players=5, computers=2, seat=3,
                        teams=[4, 3, 4, 3, 0], ai_levels=["hard", "easy"])
        current = self.save(30, **settings)
        self.save(45, **settings)
        restored = restore(current.with_name("previous-" + current.name))
        for key, value in settings.items():
            self.assertEqual(getattr(restored, key), value)
        self.assertTrue(restored.join and restored.resume)

    def vote(self, game, step, frame=None):
        # Only the staging directory depends on the running game's scratch path.
        base = trial_store.slot("solo")
        stamp = ""
        if frame is not None:
            trial_store.SCRATCH.write_bytes(bytes([frame]) * 2048)
            stamp = f"{frame}-12345-3"
        with patch.object(Path, "cwd", return_value=Path.cwd() / game), redirect_stdout(StringIO()):
            self.assertEqual(trial_store.lan_command("lan-" + step, base, stamp), 0)

    def publish(self, game, frame):
        self.vote(game, "stage", frame)
        self.vote(game, "publish")

    def test_cancel_and_overlapping_votes(self):
        self.overlap(copied=False)

    def test_copy_publication(self):
        with patch.object(os, "link", side_effect=OSError(errno.EOPNOTSUPP, "no links")):
            self.overlap(copied=True)

    def overlap(self, copied):
        current = self.save(10)
        previous = current.with_name("previous-" + current.name)
        self.save(20)
        first, second = previous.stat(), current.stat()
        self.publish("a", 30)
        self.assertTrue(os.path.samestat(previous.stat(), first))
        self.publish("b", 40)
        self.vote("a", "cancel")
        self.read(40)
        self.vote("b", "cancel")
        if not copied:
            self.assertTrue(os.path.samestat(current.stat(), second))
        self.read(20)
        self.publish("a", 35)
        self.publish("b", 45)
        self.vote("b", "cancel")
        self.read(35)
        self.vote("a", "cancel")
        self.read(20)
        self.assertTrue(os.path.samestat(previous.stat(), first))
        # A late cancellation cannot undo the newer commit, and the earlier
        # unconfirmed save must not have taken the place of frame 20.
        self.publish("a", 50)
        self.publish("b", 60)
        self.vote("b", "finish")
        self.vote("a", "cancel")
        self.read(60)
        if not copied:
            self.assertTrue(os.path.samestat(previous.stat(), second))
        self.assertEqual(previous.stat().st_mtime_ns, second.st_mtime_ns)
        with patch.dict(os.environ, RA2_TRIAL_LAN_PREVIOUS="1"):
            self.read(20)
        # If the first vote completes while the second is pending, both count.
        self.publish("a", 70)
        self.publish("b", 80)
        self.vote("a", "finish")
        self.vote("b", "finish")
        self.read(80)
        with patch.dict(os.environ, RA2_TRIAL_LAN_PREVIOUS="1"):
            self.read(70)
        self.assertFalse(list(current.parent.glob(".pending-*")))

    def test_copy_failure_and_retry(self):
        slot = self.save(10)
        with patch.object(os, "link", side_effect=OSError(errno.EPERM, "no links")):
            self.vote("a", "stage", 20)
            with patch("file_output.rename_new", return_value=False), self.assertRaises(OSError):
                self.vote("a", "publish")
            self.vote("a", "cancel")
            self.read(10)
            self.publish("a", 30)
            with patch.object(os, "replace", side_effect=PermissionError), self.assertRaises(PermissionError):
                self.vote("a", "finish")
            self.read(30)
            self.publish("a", 40)
            self.vote("a", "cancel")
            self.read(30)
            with patch.dict(os.environ, RA2_TRIAL_LAN_PREVIOUS="1"):
                self.read(10)
            self.assertFalse(list(slot.parent.glob(".pending-*")))

    def test_copy_interrupted_before_rename(self):
        with patch.object(os, "link", side_effect=OSError(errno.EOPNOTSUPP, "no links")):
            current = self.save(10)
            self.save(20)
            previous = current.with_name("previous-" + current.name)
            original = [p.read_bytes() for p in (current, previous)]
            self.vote("a", "stage", 30)
            replace = os.replace

            def interrupt(source, target):
                if target == current:
                    raise OSError(errno.ENOSPC, "save interrupted")
                replace(source, target)

            with patch.object(os, "replace", side_effect=interrupt), self.assertRaises(OSError):
                self.vote("a", "publish")
            self.assertEqual([p.read_bytes() for p in (current, previous)], original)
            self.assertEqual([row[5] for row in listed()], ["20", "10"])
            self.read(20)
            # A new match can save normally, and a late abort from the
            # interrupted match must not remove the new checkpoint.
            self.publish("b", 40)
            self.vote("b", "finish")
            self.vote("a", "cancel")
            self.read(40)
            self.assertEqual(previous.read_bytes(), original[0])
            self.assertFalse(list(current.parent.glob(".pending-*")))

    def test_copy_cancel_preserves_other_writer(self):
        with patch.object(os, "link", side_effect=OSError(errno.EPERM, "no links")):
            slot = self.save(10)
            self.save(20)
            previous = slot.with_name("previous-" + slot.name)
            first = previous.read_bytes()
            self.publish("a", 30)
            # Even a copy with identical contents and timestamps is not ours.
            other = slot.with_name("user.zip")
            other.write_bytes(slot.read_bytes())
            os.utime(other, ns=(slot.stat().st_atime_ns, slot.stat().st_mtime_ns))
            saved = other.stat()
            os.replace(other, slot)
            self.vote("a", "cancel")
            self.assertTrue(os.path.samestat(saved, slot.stat()))
            self.read(30)
            self.publish("b", 40)
            move = trial_store.move_new

            def race(source, target):
                if source == slot:
                    other.write_bytes(b"another save")
                    os.replace(other, slot)
                move(source, target)

            with patch.object(trial_store, "move_new", side_effect=race):
                self.vote("b", "cancel")
            self.assertEqual(slot.read_bytes(), b"another save")
            self.assertEqual(previous.read_bytes(), first)
            self.assertFalse(list(slot.parent.glob(".pending-*")))

    def test_backup_failure_and_retry(self):
        current = self.save(10)
        previous = current.with_name("previous-" + current.name)
        self.save(20)
        old, latest = previous.stat(), current.stat()
        with patch.dict(os.environ, RA2_CONFIG_READONLY="1"):
            with self.assertRaises(PermissionError):
                self.vote("a", "stage", 30)
            self.read(20)
        self.publish("a", 30)
        with patch.object(os, "replace", side_effect=PermissionError), self.assertRaises(PermissionError):
            self.vote("a", "finish")
        self.read(30)
        self.assertTrue(os.path.samestat(old, previous.stat()))
        self.publish("a", 40)
        self.vote("a", "cancel")
        self.read(30)
        self.assertTrue(os.path.samestat(latest, previous.stat()))
        self.assertFalse(list(current.parent.glob(".pending-*")))

    def test_backup_links(self):
        current = self.save(10)
        previous = current.with_name("previous-" + current.name)
        previous.symlink_to(current)
        self.assertEqual([row[-1] for row in listed()], [current.stem])
        self.vote("a", "stage", 20)
        with self.assertRaises(OSError):
            self.vote("a", "publish")
        self.vote("a", "cancel")
        self.assertTrue(previous.is_symlink())
        self.read(10)
        previous.unlink()
        self.save(20)
        old = previous.stat()
        loop = current.parent / ".pending-loop"
        loop.mkdir()
        for name in ("previous", "published"):
            os.link(current, loop / name)
        self.publish("a", 30)
        with self.assertRaisesRegex(OSError, "cyclic"):
            self.vote("a", "finish")
        self.assertTrue(os.path.samestat(old, previous.stat()))
        for name in ("previous", "published"):
            (loop / name).unlink()
        loop.rmdir()
        self.vote("a", "finish")
        with patch.dict(os.environ, RA2_TRIAL_LAN_PREVIOUS="1"):
            self.read(20)

    def test_manual_addresses(self):
        import lan_rules
        import mission_test

        group = dict(base_battle=True, players=5, computers=2)
        guest = self.save(14, seat=2, **group)
        os.environ.update(RA2_IPX_LOCAL="127.82.66.2", RA2_IPX_PEERS="127.82.66.1")
        self.assertTrue(lan_rules.enough_peers(2, os.environ))
        self.assertTrue(lan_rules.enough_peers(8, {}))
        self.assertTrue(lan_rules.enough_peers(3, dict(os.environ, RA2_IPX_PEERS="127.82.66.1,127.82.66.3")))

        def check(expected, *args, reply=None, message="configured LAN addresses"):
            argv = ["mission_test.py", "--interactive", sys.executable, *args]
            with patch.object(sys, "argv", argv), patch("subprocess.run") as run, redirect_stderr(StringIO()) as err:
                if reply:
                    run.return_value = SimpleNamespace(returncode=0, stdout=f"ra2-rules {reply}\n".encode())
                else:
                    run.side_effect = AssertionError("a missing address should stop before launching the game")
                self.assertEqual(mission_test.interactive(Path.cwd()), expected)
                self.assertIn(message, err.getvalue())
                self.assertEqual(run.call_count, int(bool(reply)))
                if reply:
                    self.assertNotIn("RA2_TRIAL_REQUEST_SEAT", run.call_args.kwargs["env"])

        check(lan_rules.ADDRESSES, "--host", "--base-battle", "--players", "5", "--computers", "2")
        check(lan_rules.ADDRESSES, "--load-network-save", guest.stem)
        check(lan_rules.INCOMPLETE, "--join", "--use-host-rules",
              reply=lan_rules.encode(options(resume=False, **group)))
        # A host selecting a listed save implicitly resumes. The guest
        # must still opt in, and neither mismatch may start the game.
        host = restore(self.save(21, base_battle=True))
        check(51, "--join", "--use-host-rules", reply=lan_rules.encode(host), message="Add --resume")
        check(52, "--join", "--use-host-rules", "--resume",
              reply=lan_rules.encode(options(resume=False, base_battle=True)), message="Remove --resume")

    def test_follow_retry(self):
        import lan_rules

        os.environ.update(RA2_IPX_LOCAL="127.82.66.2", RA2_IPX_PEERS="127.82.66.1",
                          RA2_TRIAL_REQUEST_SEAT="8")
        pair = lan_rules.encode(options(base_battle=True, resume=False))
        new = lan_rules.encode(options(base_battle=True, players=3, computers=1, resume=False))
        saved = lan_rules.encode(options(base_battle=True, players=3, computers=1, resume=True))

        def join(expected, *replies, resume=False):
            args = options(join=True, resume=resume, self_test=False, list_saves=False, load_save=None)
            responses = [SimpleNamespace(returncode=reply, stdout=b"") if isinstance(reply, int)
                         else SimpleNamespace(returncode=0, stdout=f"ra2-rules {reply}\n".encode())
                         for reply in replies]
            with patch("subprocess.run", side_effect=responses) as run, \
                    redirect_stdout(StringIO()) as out, redirect_stderr(StringIO()):
                code = lan_rules.request(args, ["test"], Path.cwd())
                if not code:
                    code = lan_rules.reserve(args, ["test"], Path.cwd())
                self.assertEqual(code, expected)
                seats = [call.kwargs["env"].get("RA2_TRIAL_REQUEST_SEAT") for call in run.call_args_list]
                self.assertEqual(seats, [None, "2"] if len(replies) == 2 else [None])
                self.assertEqual("received host settings" in out.getvalue(), not expected)

        join(0, pair)
        # Two humans and one computer use the group lobby. The same guest can
        # correct a missed F6 choice, but a genuine busy reply still wins.
        join(lan_rules.HOST_RESUMING, saved)
        join(0, saved, saved, resume=True)
        join(lan_rules.HOST_NEW_GAME, new, resume=True)
        join(0, new, new)
        join(lan_rules.SEAT, new, lan_rules.SEAT)
        join(lan_rules.SETTINGS, new, saved)

    def test_settings_and_map(self):
        name = "群岛.zip:地图.mmx:北岸.yrm"
        field = trial_store.directory().parent / "maps" / name
        rules = dict(base_battle=True, air_support=True, players=5, computers=2, starts=[5, 1, 4, 3, 2],
                     teams=[1, 1, 0, 2, 2], difficulty="hard", credits=15000, fog=True, starting_units=4,
                     defenses=True, engineers=True, build_off_ally=True, battlefield=str(field),
                     ai_levels=["default", "easy"])
        host = self.save(60, **rules)
        guest = self.save(62, seat=3, **rules)
        original = guest.read_bytes()
        self.assertNotIn(os.fsencode(Path.cwd()), original)
        self.assertEqual(listed()[0][1:], ["airbase", "3", "3", "2", "62", "udp", name, guest.stem])
        args = restore(guest, port=45678)
        self.assertEqual((args.join, args.host, args.seat, args.resume), (True, False, 3, True))
        for key, value in rules.items():
            self.assertEqual(getattr(args, key), value, key)
        moved = str(Path.cwd() / "别处.map")
        args = restore(host, battlefield=moved)
        self.assertEqual((args.host, args.join, args.seat, args.battlefield), (True, False, 1, moved))
        Path("mission.map").write_bytes(b"another map")
        with self.assertRaisesRegex(ValueError, "original map"):
            restore(guest, battlefield=moved)
        self.assertEqual(guest.read_bytes(), original)
        external = self.save(64, base_battle=True, battlefield=moved)
        self.assertEqual(restore(external).battlefield, "别处.map")

    def test_legacy_manual_resume(self):
        old = self.save(31, legacy=True)
        self.assertEqual(listed(), [])
        with self.assertRaisesRegex(ValueError, "--resume"):
            restore(old)
        self.read(31)
        # Before serial slots had their own prefix both transports shared the same file.
        os.environ["RA2_TRIAL_SERIAL"] = "1"
        self.read(31)
        # A valid ZIP extra field containing damaged settings still permits manual resume.
        with ZipFile(old, "a") as archive:
            archive.getinfo("turn.sav").extra = b"RA\x01\x00?"
            archive.comment = old.stem.encode()
        self.assertEqual(listed(), [])
        self.read(31)

    def test_bad_entries(self):
        good = self.save(77)
        expected = listed()
        bad = self.save(89, base_battle=True)
        profile = json.loads(os.environ["RA2_TRIAL_NETWORK_PROFILE"])

        def field(data):
            return b"RA" + len(data).to_bytes(2, "little") + data

        def rewrite(extra, stamp=b"89-12345-3"):
            with ZipFile(bad, "w") as archive:
                archive.comment = bad.stem.encode()
                archive.writestr("turn.sav", bytes(2048))
                info = archive.getinfo("turn.sav")
                info.extra, info.comment = extra, stamp
            with self.assertRaises(trial_saves.ERRORS):
                network_saves.inspect(bad.stem)
            self.assertEqual(listed(), expected)

        extra = field(json.dumps(profile).encode())
        for malformed in (b"RA", b"RA\x05\x00x", b"XX" + extra[2:], field(b"not JSON"), field(b"[]"),
                          extra * 2, field(b"x" * 4097)):
            rewrite(malformed)
        for updates in (dict(players=3), dict(side="blue"), dict(difficulty="hard"), dict(kind="solo"),
                        dict(ai_levels=["hard"]), dict(strait=True), dict(strait=False, naval_support=True),
                        dict(strait=True, naval_support=True, players=3)):
            rewrite(field(json.dumps(dict(profile, rules=dict(profile["rules"], **updates))).encode()))
        for source in ("../../file.map", "/home/player/file.map", "x\tmap", "a\nb"):
            invalid = dict(profile, source=source, rules=dict(profile["rules"], starts=[1, 2]))
            rewrite(field(json.dumps(invalid).encode()))
        for stamp in (b"0-1-0", b"1-2-7", b"1-4294967296-1", b"\xff"):
            rewrite(extra, stamp)
        bad.write_bytes(b"broken ZIP")
        self.assertEqual(listed(), expected)
        for prefix in ("../p2-c0-s1-", "p3-c2-s1-", "p3-c1-s3-", "serial-p3-c0-s1-"):
            with self.assertRaises(ValueError):
                network_saves.inspect(prefix + good.stem.split("-", 3)[-1])

    def test_read_checks_world(self):
        path = self.save(52)
        contents = path.read_bytes()
        path.write_bytes(contents.replace(bytes([52]) * 2048, bytes(2048), 1))
        # The menu only reads metadata. Loading must verify the world before writing it.
        self.assertEqual(listed()[0][-1], path.stem)
        trial_store.SCRATCH.unlink()
        with self.assertRaises(BadZipFile):
            trial_store.lan_command("lan-read", trial_store.slot("solo"), "")
        self.assertFalse(trial_store.SCRATCH.exists())


if __name__ == "__main__":
    unittest.main()
