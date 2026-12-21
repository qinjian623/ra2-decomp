# SPDX-License-Identifier: GPL-3.0-or-later
"""Names shared by the map reader, editable missions and offline saves."""
from pathlib import Path

MAP_TYPES = (".map", ".yrm", ".mpr")
PACKAGES = (".mmx", ".yro")


def split_reference(name):
    # Only the outer file has a directory. Keep the complete selection even
    # when a ZIP contains a map package with several entries.
    filename, separator, members = name.partition(":")
    path = Path(filename)
    return path, path.name + separator + members


def _filename_key(name):
    # Match the engine's single-character uppercase conversion.
    result = []
    for c in name:
        upper = c.upper()
        if len(upper) != 1:
            upper = c.title()
        result.append(upper if len(upper) == 1 else c)
    return "".join(result)


def local_spelling(directory, name):
    """Find a single path component. The caller still checks type and links."""
    exact = directory / name
    try:
        exact.lstat()
    except FileNotFoundError:
        wanted = _filename_key(name)
        match = None
        for path in directory.iterdir():
            if _filename_key(path.name) != wanted:
                continue
            if match is not None:
                raise ValueError(f"ambiguous filename: {name}")
            match = path
        # Preserve the requested name for the caller's missing-file error.
        if match is not None:
            return match
    return exact


def map_directory(folder):
    """Resolve a typed map directory before starting the engine there."""
    if folder.is_dir():
        return folder.resolve()
    parent = Path(folder.anchor)
    for part in folder.parts[bool(folder.anchor):]:
        try:
            item = local_spelling(parent, part)
        except ValueError as exc:
            raise ValueError(f"map directory not found: {folder} ({exc})") from exc
        if part == ".." or item.is_symlink() or not item.is_dir():
            raise ValueError(f"map directory not found: {folder}")
        parent = item
    return parent.resolve()


def valid_map_name(name):
    """Check a directory-free reference. The engine enumerates package entries."""
    parts = name.split(":")
    if (not name.isprintable() or "/" in name or "\\" in name or
            any(part in ("", ".", "..") for part in parts)):
        return False
    outer = Path(parts[0]).suffix.lower()
    if len(parts) == 1:
        return outer in MAP_TYPES + PACKAGES + (".zip",)
    # Standalone MIX packages also allow explicitly named members without
    # an extension. read_mix_asset can open up to eight nested archives.
    if outer == ".mix":
        return len(parts) <= 9
    if outer in PACKAGES:
        return len(parts) == 2
    if outer != ".zip":
        return False
    member = Path(parts[1]).suffix.lower()
    if len(parts) == 2:
        return member in MAP_TYPES + PACKAGES
    return len(parts) == 3 and member in PACKAGES and Path(parts[2]).suffix.lower() in MAP_TYPES
