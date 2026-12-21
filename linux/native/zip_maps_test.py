#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the ZIP map helper through the native launcher's byte interface."""
from pathlib import Path
import os
import stat
from struct import pack_into
import subprocess
import sys
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo


def test(root):
    script = Path(__file__).resolve().with_name("zip_maps.py")
    path = root / "地图 包.zip"

    def run(action, *args, fail=False):
        result = subprocess.run([sys.executable, "-I", "-B", script, action, path, *args],
                                cwd=root, capture_output=True, timeout=10)
        if fail:
            assert result.returncode != 0 and not result.stdout, (args, result.returncode)
            assert b"Traceback" not in result.stderr, result.stderr
        else:
            assert result.returncode == 0 and not result.stderr, result.stderr
        assert list(root.iterdir()) == [path]
        return result.stdout

    os.mkfifo(path)
    run("list", fail=True)
    path.unlink()

    binary = bytes(range(256)) * 300
    longest = "界" * 83 + "ok.map"  # Exactly 255 UTF-8 bytes.
    with ZipFile(path, "w") as archive:
        archive.comment = b"map pack"
        archive.writestr("中文/河口 1.MAP", binary, ZIP_DEFLATED)
        archive.writestr("Two/Levels/Beach.YRM", b"\x00map\xff")
        archive.writestr("base.mpr", b"base")
        archive.writestr("拦截.yRo", b"mission")
        archive.writestr("small.mmx", b"pack")
        archive.writestr(longest, b"fit")
        for name in ("skip.txt", ".secret.map", ".folder/skip.map", "__MACOSX/Beach.YRM",
                     "a/__macosx/skip.map", "../skip.map", "/root.map", "a//skip.map",
                     "a/../hidden.map", "c:/skip.map", "prefix:file.map", "sub\\skip.map",
                     "line\nbreak.map", "tab\tname.map", "x" + longest, "hidden/no.map"):
            archive.writestr(name, b"ignored")
        for name, mode in (("symlink.map", stat.S_IFLNK << 16), ("pipe.map", stat.S_IFIFO << 16),
                           ("device.map", stat.S_IFCHR << 16), ("dir.map", stat.S_IFDIR << 16),
                           ("hidden/", 0x12), ("reparse.map", 0x400)):
            entry = ZipInfo(name)
            entry.external_attr = mode
            archive.writestr(entry, b"skip")
    assert run("list") == f"河口 1.MAP\nBeach.YRM\nbase.mpr\n拦截.yRo\nsmall.mmx\n{longest}\n".encode()
    assert run("read", "") == binary and run("read", "河口 1.map") == binary
    assert run("read", "BEACH.yrm") == b"\x00map\xff"
    run("read", "Two/Levels/Beach.YRM", fail=True)

    with ZipFile(path, "w") as archive:
        archive.writestr("a/Dock.map", b"a")
        archive.writestr("b/dock.MAP", b"b")
    run("list", fail=True)
    run("read", "", fail=True)

    with ZipFile(path, "w") as archive:
        archive.writestr("first.map", binary)
    data = bytearray(path.read_bytes())
    # Damage the second chunk. No bytes of the first may reach stdout.
    data[30 + len("first.map") + 65536] ^= 1
    path.write_bytes(data)
    run("read", "FIRST.MAP", fail=True)

    # Alter individual directory fields without allocating large maps or
    # requiring an encryption tool. Unsupported members must not be read.
    central = data.index(b"PK\x01\x02")
    for field, fmt, value in ((8, "<H", 1), (10, "<H", 12), (24, "<I", 64 * 1024**2 + 1)):
        changed = data.copy()
        pack_into(fmt, changed, central + field, value)
        path.write_bytes(changed)
        assert run("list") == b""
        run("read", "", fail=True)
    pack_into("<I", data, len(data) - 22 + 12, 1024**2 + 1)
    path.write_bytes(data)
    run("list", fail=True)
    with ZipFile(path, "w") as archive:
        for i in range(513):
            archive.writestr(f"{i}.map", b"x")
    run("list", fail=True)
    with path.open("wb") as out:
        out.truncate(64 * 1024**2 + 1)
    run("list", fail=True)
    path.write_bytes(b"not an archive")
    run("list", fail=True)
    print("ZIP map listing, binary reads, names, file types, CRC and limits OK")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 zip maps ") as directory:
        test(Path(directory))
