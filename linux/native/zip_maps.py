#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""List or read map members of a ZIP without extracting paths to disk."""
import os
import stat
import struct
import sys
import zipfile
import zlib


LIMIT = 64 * 1024 * 1024
MAX_DIRECTORY = 1024 * 1024
MAX_ENTRIES = 4096
MAX_MAPS = 512
EXTENSIONS = (".map", ".yrm", ".mpr", ".yro", ".mmx")


def check_directory(stream):
    status = os.fstat(stream.fileno())
    if not stat.S_ISREG(status.st_mode) or status.st_size > LIMIT:
        raise ValueError("expected a regular ZIP file up to 64 MiB")
    # ZipFile builds all ZipInfo objects on open. Check the same end record
    # it uses (including ZIP64) before it allocates the central directory.
    end = zipfile._EndRecData(stream)
    if not end:
        raise ValueError("invalid ZIP file")
    if end[zipfile._ECD_SIZE] > MAX_DIRECTORY or end[zipfile._ECD_ENTRIES_TOTAL] > MAX_ENTRIES:
        raise ValueError("ZIP directory too large")


def maps(archive):
    entries = archive.infolist()
    if len(entries) > MAX_ENTRIES:
        raise ValueError("too many ZIP entries")
    hidden = tuple(i.filename for i in entries if i.is_dir() and
                   (i.external_attr & 0x402 or stat.S_ISLNK(i.external_attr >> 16)))
    result = {}
    for info in entries:
        if (info.flag_bits & 0x61 or info.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED)
                or info.file_size > LIMIT or info.compress_size > LIMIT):
            continue
        # A missing Unix type is normal for DOS archives and Python writestr.
        # Also skip DOS hidden, volume, directory and reparse-point attributes.
        if stat.S_IFMT(info.external_attr >> 16) not in (0, stat.S_IFREG) or info.external_attr & 0x41a:
            continue
        name = info.filename
        if (not name.isprintable() or "\x00" in info.orig_filename or "\\" in name or ":" in name
                or name.startswith(hidden)):
            continue
        parts = name.split("/")
        if any(not p or p.startswith(".") or p.casefold() == "__macosx" for p in parts):
            continue
        leaf = parts[-1]
        key = leaf.casefold()
        if not key.endswith(EXTENSIONS) or len(leaf.encode("utf-8")) > 255:
            continue
        if key in result:
            raise ValueError("ambiguous map filename")
        if len(result) >= MAX_MAPS:
            raise ValueError("too many maps in ZIP")
        result[key] = leaf, info
    return result


def command(args):
    if not ((len(args) == 2 and args[0] == "list") or (len(args) == 3 and args[0] == "read")):
        raise ValueError("usage: zip_maps.py list ZIP | read ZIP LEAF")
    # Check for regular files without waiting for a writer on a named pipe.
    fd = os.open(args[1], os.O_RDONLY | os.O_NONBLOCK | os.O_NOFOLLOW)
    with os.fdopen(fd, "rb") as stream:
        check_directory(stream)
        with zipfile.ZipFile(stream) as archive:
            items = maps(archive)
            if args[0] == "list":
                return "".join(leaf + "\n" for leaf, _ in items.values()).encode("utf-8")
            key = args[2].casefold() if args[2] else next(iter(items), None)
            if key not in items:
                raise ValueError("map not found in ZIP")
            info = items[key][1]
            # Bound each inflation request and finish the CRC check before
            # handing even the first byte of the map to the native reader.
            data = bytearray()
            with archive.open(info) as source:
                while block := source.read(65536):
                    data.extend(block)
                    if len(data) > info.file_size:
                        raise ValueError("map exceeds its declared size")
            if len(data) != info.file_size:
                raise ValueError("incomplete map in ZIP")
            return data


if __name__ == "__main__":
    try:
        sys.stdout.buffer.write(command(sys.argv[1:]))
    except (OSError, EOFError, ValueError, OverflowError, RuntimeError, struct.error,
            zipfile.BadZipFile, zlib.error) as error:
        print(f"zip_maps: {error}", file=sys.stderr)
        sys.exit(1)
