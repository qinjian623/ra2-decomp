#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Prepare the i386 payload on Linux, then join the three initramfs layers."""
import argparse
import gzip
import hashlib
from pathlib import Path, PurePosixPath
import shutil
import stat
import sys
import tempfile

HERE = Path(__file__).resolve().parent
LIB = "build/linux-deps/multilib/usr/lib32"
PROGRAMS = ("build/game32/ra2", "build/game32/ra2_bootstrap_test", "build/game32/ra2-preview")


def pad(file):
    file.write(b"\0" * (-file.tell() % 4))


class Archive:
    """Linux newc. No host uid, timestamps or hard links."""
    def __init__(self, stream):
        self.stream = stream
        self.entries = set()

    def add(self, name, data, mode, major=0, minor=0):
        name = str(name)
        if name in self.entries:
            raise ValueError(f"Duplicate initramfs member {name}")
        for parent in reversed(PurePosixPath(name).parents):
            if str(parent) != "." and str(parent) not in self.entries:
                self.add(str(parent), b"", stat.S_IFDIR | 0o755)
        self.entries.add(name)
        path = name.encode("utf-8") + b"\0"
        fields = (len(self.entries), mode, 0, 0, 1, 0, len(data), 0, 0, major, minor, len(path), 0)
        self.stream.write(b"070701" + b"".join(b"%08x" % field for field in fields) + path)
        pad(self.stream)
        self.stream.write(data)
        pad(self.stream)

    def finish(self):
        self.add("TRAILER!!!", b"", 0)


def checked_files(root):
    files = {}
    for line in (root / "SHA256SUMS").read_text(encoding="utf-8").splitlines():
        digest, name = line.split("  ", 1)
        rel = PurePosixPath(name)
        if (rel.is_absolute() or ".." in rel.parts or str(rel) != name or name in files
                or not rel.parts or "\0" in name):
            raise ValueError(f"Invalid entry in SHA256SUMS: {name!r}")
        path = root / rel
        if path.resolve(strict=True) != path or not path.is_file():
            raise ValueError(f"Expected regular file: {name}")
        if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError(f"Checksum mismatch: {name}")
        files[name] = path
    return files


def permissions(name):
    # Some archive extractors lose the Unix execution bit. The set of guest
    # entry points is fixed. Do not give execute permission to arbitrary data.
    executable = name in (*PROGRAMS, "ra2", "play-river", "linux/toolchain/run.sh",
                          f"{LIB}/ld-linux.so.2")
    return stat.S_IFREG | (0o755 if executable else 0o644)


def engine(root, stream):
    # Use the same ELF dependency parser as the portable Linux build. Xorg
    # renders on the guest CPU, so no Mesa, Wayland or host DRI drivers here.
    sys.dont_write_bytecode = True
    sys.path.insert(0, str(HERE.parent / "linux/toolchain"))
    import portable

    files = checked_files(root.resolve(strict=True))
    required = set(PROGRAMS) | {"ra2", "linux/toolchain/run.sh", "linux/native/mission_test.py",
                                "examples/training.map", "licenses/LICENSE", "licenses/COPYING.md"}
    missing = required - files.keys()
    if missing:
        raise ValueError(f"Not a complete Linux package: {sorted(missing)}")
    keep = set()
    for name in files:
        if name in (*PROGRAMS, "ra2", "play-river", "README.md") or name.startswith(
                ("linux/", "examples/", "licenses/", "build/game32/trial-score/")):
            keep.add(name)
    todo = {"ld-linux.so.2", "libasound.so.2", "libpulse.so.0"}
    for line in (HERE.parent / "linux/toolchain/runtime.txt").read_text().splitlines():
        if line.startswith("[") and line != "[x11]":
            break
        if not line.startswith("["):
            todo.update(line.partition("#")[0].split())
    for program in PROGRAMS:
        todo.update(portable.needed(files[program]))
    while todo:
        name = f"{LIB}/{todo.pop()}"
        if name in keep:
            continue
        if name not in files:
            raise ValueError(f"Missing {name}. Build the desktop Linux package.")
        keep.add(name)
        todo.update(portable.needed(files[name]))

    archive = Archive(stream)
    for name in sorted(keep):
        path = files[name]
        archive.add(f"opt/ra2/{name}", path.read_bytes(), permissions(name))
    archive.finish()
    print(f"Included {len(keep)} files from the checked portable package")


def boot(guest, engine_file, output):
    for path in (guest, engine_file):
        with path.open("rb") as source:
            if source.read(2) != b"\x1f\x8b":
                raise ValueError(f"Expected a gzip initramfs layer: {path}")
            source.seek(0)
            shutil.copyfileobj(source, output)
        pad(output)
    archive = Archive(output)
    for name, mode in (("init", 0o755), ("session.py", 0o644)):
        archive.add(name, (HERE / "guest" / name).read_bytes(), stat.S_IFREG | mode)
    archive.finish()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    pack = commands.add_parser("engine", help="From the unpacked Linux desktop package")
    pack.add_argument("folder", type=Path)
    pack.add_argument("output", type=Path)
    join = commands.add_parser("boot", help="Combine guest rootfs and i386 payload")
    join.add_argument("rootfs", type=Path)
    join.add_argument("engine", type=Path)
    join.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.output.parent) as tmp:
        target = Path(tmp) / "image"
        with target.open("wb") as file:
            if args.command == "engine":
                with gzip.GzipFile(filename="", mode="wb", compresslevel=6, fileobj=file, mtime=0) as stream:
                    engine(args.folder, stream)
            else:
                boot(args.rootfs, args.engine, file)
        target.replace(args.output)
    print(f"{args.output}: {args.output.stat().st_size / 2**20:.1f} MiB")


if __name__ == "__main__":
    main()
