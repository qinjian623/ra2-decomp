# SPDX-License-Identifier: GPL-3.0-or-later
"""Host-independent tests for app packaging and event device selection."""
import gzip
import hashlib
from io import BytesIO
from pathlib import Path
import stat
import tempfile
import unittest
from unittest.mock import patch

import image
from guest import session


def decode(stream):
    members = {}
    while True:
        if stream.read(6) != b"070701":
            raise ValueError("Expected newc")
        fields = [int(stream.read(8), 16) for _ in range(13)]
        path = stream.read(fields[11])[:-1].decode()
        stream.read(-stream.tell() % 4)
        data = stream.read(fields[6])
        stream.read(-stream.tell() % 4)
        if path == "TRAILER!!!":
            return members
        members[path] = (fields, data)


class ImageTest(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name).resolve()

    def test_archive(self):
        output = BytesIO()
        writer = image.Archive(output)
        writer.add("dev/console", b"", stat.S_IFCHR | 0o600, 5, 1)
        writer.add("usr/share/测试", b"12345", stat.S_IFREG | 0o644)
        with self.assertRaises(ValueError):
            writer.add("dev/console", b"", 0)
        writer.finish()
        entries = decode(BytesIO(output.getvalue()))
        self.assertTrue(stat.S_ISDIR(entries["usr/share"][0][1]))
        self.assertEqual(entries["dev/console"][0][9:11], [5, 1])
        self.assertEqual(entries["usr/share/测试"][1], b"12345")

    def test_boot_alignment(self):
        # The gzip layers need not end on a 4-byte boundary. The newc
        # archive must start on one even when both layers are unaligned.
        for length in (0, 1, 2, 3):
            layer = self.root / "part"
            layer.write_bytes(gzip.compress(b"x" * length, mtime=0))
            output = BytesIO()
            image.boot(layer, layer, output)
            offset = output.getvalue().index(b"070701")
            self.assertEqual(offset % 4, 0)
            output.seek(offset)
            items = decode(output)
            self.assertEqual(items["init"][0][1], stat.S_IFREG | 0o755)
            self.assertEqual(items["session.py"][1], (image.HERE / "guest/session.py").read_bytes())

    def test_permissions(self):
        for name in ("ra2", "linux/toolchain/run.sh", "build/game32/ra2", f"{image.LIB}/ld-linux.so.2"):
            self.assertEqual(image.permissions(name), stat.S_IFREG | 0o755)
        self.assertEqual(image.permissions("examples/river/RIVER.MAP"), stat.S_IFREG | 0o644)

    def test_input_checksum_and_path(self):
        root = self.root / "portable"
        root.mkdir()
        digest = hashlib.sha256(b"sample").hexdigest()
        (root / "ra2").write_bytes(b"sample")
        sums = root / "SHA256SUMS"
        sums.write_text(f"{digest}  ra2\n")
        self.assertEqual(image.checked_files(root), {"ra2": root / "ra2"})
        (root / "ra2").write_bytes(b"bad")
        with self.assertRaisesRegex(ValueError, "Checksum"):
            image.checked_files(root)
        (self.root / "outside").write_bytes(b"sample")
        (root / "link").symlink_to(self.root / "outside")
        for name in ("../outside", "/outside", "link", "unlisted/../ra2"):
            sums.write_text(f"{digest}  {name}\n")
            with self.assertRaises(ValueError):
                image.checked_files(root)

    def test_launch_modes(self):
        for mode, flag in (("battle", "--base-battle"), ("river", "--river")):
            for size in ("1024x768", "1280x800", "1600x900", "1920x1080"):
                self.assertEqual(session.game_arguments(mode, size),
                                 ["--mission-test", flag, "--resolution", size])
        self.assertEqual(session.game_arguments("tools", "1280x800"), ["--tools"])
        self.assertEqual(session.game_arguments("original", "1280x800"),
                         ["--game-dir", Path("/media"), "--original-menu"])

    def test_usb_capabilities(self):
        for event, ev, key in (("event3", "120013", "1 40000000"),
                               ("event1", "1b", "10000 0 0 0 0"),
                               ("event5", "3", "0")):
            folder = self.root / event / "device/capabilities"
            folder.mkdir(parents=True)
            (folder / "ev").write_text(ev)
            (folder / "key").write_text(key)
        with patch.object(session, "Path", return_value=self.root):
            self.assertEqual(session.devices(), {"Keyboard": "event3", "Pointer": "event1"})


if __name__ == "__main__":
    unittest.main()
