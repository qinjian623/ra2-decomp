# SPDX-License-Identifier: GPL-3.0-or-later
"""Stage a campaign's local movies under the names used by Play_Movie."""
import errno
import os
from pathlib import Path
import shutil
import stat

from battlefield_reference import local_spelling
from mission_test import to_ini

MOVIE_FIELDS = ("Intro", "Win", "Lose")


def stage_movie(source, target):
    # The game opens regular files with O_NOFOLLOW and uses signed 32-bit sizes.
    info = source.lstat()
    if not stat.S_ISREG(info.st_mode) or not 12 <= info.st_size <= 0x7fffffff:
        raise ValueError("expected a regular movie file smaller than 2 GiB")
    fd = os.open(source, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    with os.fdopen(fd, "rb") as stream:
        if not os.path.samestat(info, os.fstat(fd)):
            raise ValueError("movie file changed while opening it")
        header = stream.read(12)
        if target.suffix == ".BIK":
            valid = header.startswith(b"BIK")
        else:
            valid = header.startswith(b"FORM") and header[8:] == b"WVQA"
        if not valid:
            raise ValueError(f"invalid {target.suffix} movie header")
        try:
            os.link(source, target, follow_symlinks=False)
        except OSError as exc:
            # The private trial directory may be on a separate filesystem.
            if exc.errno not in (errno.EXDEV, errno.EPERM, errno.EACCES, errno.EMLINK, errno.EOPNOTSUPP):
                raise
            stream.seek(0)
            with target.open("xb") as output:
                shutil.copyfileobj(stream, output, 1024 * 1024)
        else:
            if not os.path.samestat(info, target.lstat()):
                target.unlink()
                raise ValueError("movie file changed while linking it")


def local_captions(directory):
    """Find sections by the original stem before assigning short movie names."""
    result = {}
    try:
        with os.scandir(directory) as entries:
            names = {entry.name for entry in entries if entry.name.lower() in ("subtitlemd.txt", "subtitle.txt")}
    except OSError:
        return result
    for name in ("subtitlemd.txt", "subtitle.txt"):
        options = sorted(item for item in names if item.lower() == name)
        if not options or (len(options) > 1 and name not in options):
            continue
        path = directory / (name if name in options else options[0])
        try:
            # Optional caption files should not interrupt playback. Only read
            # regular files, never a pipe or link beside the selected movie.
            fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
            with os.fdopen(fd, "rb") as stream:
                info = os.fstat(fd)
                if not stat.S_ISREG(info.st_mode) or info.st_size > 4 * 1024 * 1024:
                    continue
                content = stream.read(info.st_size).decode("utf-16le").lstrip("\ufeff")
        except (OSError, UnicodeError):
            continue
        stem = None
        for line in content.splitlines():
            line = line.strip()
            if line.lower().startswith(("beginmovie ", "beginmovie\t")):
                stem = line[10:].strip().casefold()
                lines = []
            elif stem and line.lower() == "endmovie":
                if lines:
                    result.setdefault(stem, tuple(lines))
                stem = None
            elif stem and line.startswith("<") and line.endswith(">") and len(line.encode("utf-16le")) < 2048:
                lines.append(line)
    return result


class MissionMovies:
    def __init__(self, root, *, replay=False):
        self.root = root
        self.replay = replay
        self.files = {}
        self.aliases = []
        self.captions = {}
        self.sections = []

    def add(self, source, scope, key, name, *, chapter=1, missing_intros=None):
        section = 'Movies' if key.isdecimal() else 'Basic'
        suffix = Path(name).suffix.upper()
        if (not source or suffix not in (".BIK", ".VQA") or len(os.fsencode(name)) > 255 or not name.isprintable() or
                any(c in name for c in "/\\:")):
            raise ValueError(f"{section}/{key} must name a .bik or .vqa file in the mission directory")
        # Movie_Find_Movie_File cuts at the first dot and tries BIK before VQA.
        # Separate stems keep two different formats with one source stem distinct.
        alias = scope + key[0]
        # A replay needs the same map, art and movie indices, but never plays
        # a cutscene. Do not even look up the source file during playback.
        if not self.replay:
            target = self.root / (alias + suffix)
            try:
                original = local_spelling(source.parent, name)
                if key == "Intro" and missing_intros is not None:
                    # The archive only identifies the campaign. Load_Game will
                    # tell us which opening scenes are behind the player.
                    # lstat also sees dangling links, which stage_movie rejects.
                    try:
                        original.lstat()
                    except FileNotFoundError:
                        missing_intros[chapter] = name
                        self.aliases.append(alias)
                        return alias
                # Reuse a local copy when several chapters share a large movie.
                stage_movie(self.files.get(original, original), target)
            except (OSError, ValueError) as exc:
                reason = exc.strerror if isinstance(exc, OSError) else str(exc)
                raise ValueError(f"{section}/{key} ({name}): {reason}") from exc
            self.files.setdefault(original, target)
            if original.parent not in self.captions:
                self.captions[original.parent] = local_captions(original.parent)
            lines = self.captions[original.parent].get(original.stem.casefold())
            if lines:
                # The engine still parses the times, colours, placement and text.
                self.sections.extend((f"BeginMovie {alias}", *lines, "EndMovie"))
        self.aliases.append(alias)
        return alias

    def finish(self):
        if self.aliases:
            entries = "".join(f"{i}={alias}\n" for i, alias in enumerate(self.aliases))
            with (self.root / "artmd.ini").open("ab") as art:
                art.write(to_ini("\n[Movies]\n" + entries))
        if self.sections:
            (self.root / "subtitlemd.txt").write_bytes("\r\n".join(self.sections).encode("utf-16le"))
