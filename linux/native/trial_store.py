#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Store a generated mission's engine save independently of its scratch directory."""
from contextlib import contextmanager
import errno
import fcntl
import hashlib
import os
from pathlib import Path
import stat
import sys
from zipfile import BadZipFile, ZIP_STORED, ZipFile

import file_output
from file_output import output_file


SCRATCH = Path("trial.disk")
MAX_SIZE = 128 << 20
EMPTY, INCOMPATIBLE, UNAVAILABLE = 2, 3, 4


def directory():
    base = os.environ.get("XDG_DATA_HOME")
    folder = Path(base) if base else Path(os.environ.get("HOME", "")) / ".local" / "share"
    if not folder.is_absolute():
        raise OSError("expected an absolute XDG_DATA_HOME or HOME")
    return folder / "ra2-decomp" / "trials"


def slot(kind, root=Path()):
    if kind not in ("solo", "skirmish", "production", "flight", "naval", "base", "airbase", "campaign", "scenario"):
        raise ValueError("unknown trial")
    # Generated map data includes player starts. The path to the original
    # map, the user's language, and the build directory can all change.
    key = hashlib.sha256(b"trial-1")
    files = ["mission.map", "rulesmd.ini", "artmd.ini", "TemperatMD.ini", "aimd.ini"]
    if kind == "campaign":
        files.append("mapselmd.ini")
        # The built-in campaign has two fixed aliases. Custom campaigns use
        # the same first alias and one additional file per subsequent stage.
        chapters = sorted(p.name for p in root.glob("part[0-9][0-9].map"))
        files.extend(chapters or ["intercept.map"])
    for name in files:
        path = root / name
        if name == "aimd.ini" and not path.exists():
            continue
        key.update(hashlib.sha256(path.read_bytes()).digest())
    return directory() / f"{kind}-{key.hexdigest()}.zip"


def valid_size(n):
    return 1536 < n <= MAX_SIZE and n % 512 == 0


def named_slot(base, name):
    # One UTF-16 unit in the game edit control can use up to three UTF-8 bytes.
    # Hex also keeps dots, spaces and separators out of the path component.
    if (not name or name.strip() != name or not name.isprintable() or
            len(name.encode("utf-16-le")) > 48 or "/" in name or "\\" in name):
        raise ValueError("invalid save name")
    folder = base.with_suffix(".slots")
    if folder.is_symlink():
        raise OSError("expected a save directory")
    return folder / (name.encode("utf-8").hex() + ".zip")


def list_slots(base, include_quick=False):
    folder = base.with_suffix(".slots")
    if folder.is_symlink():
        raise OSError("expected a save directory")
    entries = []
    for path in folder.iterdir() if folder.exists() else ():
        if path.suffix != ".zip":
            continue
        try:
            name = bytes.fromhex(path.stem).decode("utf-8")
            if named_slot(base, name) != path:
                continue
            info = path.lstat()
        except (ValueError, FileNotFoundError):
            continue
        if stat.S_ISREG(info.st_mode):
            entries.append((info.st_mtime_ns, name))
    for _, name in sorted(entries, reverse=True):
        sys.stdout.buffer.write(name.encode("utf-8") + b"\n")
    if include_quick and not base.is_symlink() and base.is_file():
        # A slash cannot appear in a player-supplied slot name.
        sys.stdout.buffer.write(b"/F6\n")
    return 0


def identity(path):
    # The quick slot's original comment stays byte-for-byte compatible.
    if path.parent.suffix == ".slots":
        return (path.parent.stem + ":" + path.stem).encode("ascii")
    # The previous LAN save is the exact archive from the same seat.
    # Keep the original ZIP comment, including the transport when present.
    if path.parent.name == "network":
        return path.stem.removeprefix("previous-").encode("ascii")
    return path.stem.encode("ascii")


def write(path, *, replace=True, network_profile=b""):
    if os.environ.get("RA2_CONFIG_READONLY") == "1":
        raise PermissionError("RA2_CONFIG_READONLY=1")
    if not valid_size(SCRATCH.stat().st_size):
        raise ValueError("incomplete save")
    path.parent.mkdir(parents=True, exist_ok=True, mode=0o700)
    if path.is_symlink() or (path.exists() and not path.is_file()):
        raise OSError("expected a regular save file")
    with output_file(path, replace=replace) as output:
        with ZipFile(output, "w") as package:
            package.comment = identity(path)
            package.write(SCRATCH, "turn.sav")
            # Keep the existing archive identity and engine data unchanged.
            # The single member's comment is optional for older saves.
            profile = os.environ.get("RA2_TRIAL_PROFILE", "").encode("utf-8")
            if len(profile) <= 4096:
                package.getinfo("turn.sav").comment = profile
            if 0 < len(network_profile) <= 4096:
                # The private RA field belongs to the central directory.
                # Keep both existing comments and turn.sav byte-compatible
                # so older builds can still use manual --resume.
                package.getinfo("turn.sav").extra = (b"RA" + len(network_profile).to_bytes(2, "little")
                                                      + network_profile)
        output.flush()
        os.fsync(output.fileno())
    print(f"ra2: saved trial to {path}")
    return 0


@contextmanager
def archive(path):
    fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    with os.fdopen(fd, "rb") as source:
        info = os.fstat(fd)
        if not stat.S_ISREG(info.st_mode) or info.st_size > MAX_SIZE + 5120:
            raise ValueError("invalid save size")
        with ZipFile(source) as package:
            if package.comment != identity(path) or package.namelist() != ["turn.sav"]:
                raise ValueError("wrong map, settings or save name")
            item = package.getinfo("turn.sav")
            if (item.compress_type != ZIP_STORED or item.file_size != item.compress_size or
                    not valid_size(item.file_size)):
                raise ValueError("invalid save member")
            yield package, item, info


def read(path):
    try:
        with archive(path) as (package, item, _):
            # ZipFile.read verifies the CRC before the game touches its world.
            data = package.read(item)
            if len(data) != item.file_size:
                return INCOMPATIBLE
            SCRATCH.write_bytes(data)
    except FileNotFoundError:
        return EMPTY
    print(f"ra2: restored trial from {path}")
    return 0


def lan_slot(base, *, legacy=False):
    # Current and previous F6 archives are per human seat. Two clients
    # can share XDG_DATA_HOME. Transport addresses never enter the key.
    players = int(os.environ.get("RA2_TRIAL_PLAYERS", "0"))
    cpus = int(os.environ.get("RA2_TRIAL_COMPUTERS", "0"))
    seat = int(os.environ.get("RA2_TRIAL_SEAT", "0"))
    if not (2 <= players <= 8 and 0 <= cpus <= players - 2 and 1 <= seat <= players - cpus):
        raise ValueError("invalid LAN players")
    prefix = "serial-" if not legacy and os.environ.get("RA2_TRIAL_SERIAL") == "1" else ""
    return base.parent / "network" / f"{prefix}p{players}-c{cpus}-s{seat}-{base.name}"


def lan_stamp(value):
    words = value.split("-")
    if len(words) != 3 or any(not word.isascii() or not word.isdecimal() or len(word) > 10 for word in words):
        raise ValueError("invalid network save metadata")
    tick, checksum, speed = map(int, words)
    if not (1 <= tick < 2**31 and 0 <= checksum < 2**32 and 0 <= speed <= 6):
        raise ValueError("invalid network save frame, checksum or speed")
    return f"{tick}-{checksum}-{speed}"


def lan_command(operation, base, stamp):
    path = lan_slot(base)
    backup = path.with_name("previous-" + path.name)
    if path.parent.is_symlink():
        raise OSError("expected a regular network save directory")
    if operation == "lan-read" and not stamp:
        if os.environ.get("RA2_TRIAL_LAN_PREVIOUS") == "1":
            # Never substitute a different save or transport for a chosen ID.
            path = backup
        elif not path.exists() and not path.is_symlink():
            # Before serial slots were separate they shared the UDP filename.
            path = lan_slot(base, legacy=True)
        try:
            with archive(path) as (package, item, _):
                info = lan_stamp(item.comment.decode("ascii"))
                data = package.read(item)
                if len(data) != item.file_size:
                    return INCOMPATIBLE
                SCRATCH.write_bytes(data)
                print(info)
                return 0
        except FileNotFoundError:
            return EMPTY
    if os.environ.get("RA2_CONFIG_READONLY") == "1":
        raise PermissionError("RA2_CONFIG_READONLY=1")
    # Use one staging directory per running process and keep the usual
    # archive comment. The move to the final slot stays on the same device.
    pending = path.parent / (".pending-" + hashlib.sha256(os.fsencode(Path.cwd())).hexdigest()[:24]) / path.name
    if pending.parent.is_symlink():
        raise OSError("expected a regular staging directory")
    if operation == "lan-stage" and stamp:
        # A failed backup rename must not make every later F6 fail at link().
        # Retry only our own already-confirmed vote, never a cancelled one.
        if any((pending.parent / name).exists() for name in ("confirmed", "copy-confirmed")):
            lan_command("lan-finish", base, "")
        os.environ["RA2_TRIAL_PROFILE"] = lan_stamp(stamp)
        return write(pending, network_profile=os.environ.get("RA2_TRIAL_NETWORK_PROFILE", "").encode("utf-8"))
    if stamp or operation not in ("lan-publish", "lan-finish", "lan-cancel"):
        raise ValueError("unknown LAN save operation")
    # Each vote runs in a separate helper. Serialize just the link/rename
    # operations, never the wait for the other players. Closing releases the
    # lock even if this helper is interrupted.
    fd = os.open(path.parent, os.O_DIRECTORY | os.O_NOFOLLOW)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX)
        return lan_publish(operation, path, backup, pending)
    finally:
        os.close(fd)


def move_new(source, target):
    if not file_output.rename_new(source, target):
        raise OSError("LAN saves on this volume require rename without replacement")


def copy_save(source, target):
    # A private rollback copy on a volume without hard links. Never expose
    # the copy under either slot name until it is complete and synced.
    info = source.lstat()
    with output_file(target, replace=False) as dst:
        version = revision(source, dst)
        dst.flush()
        os.utime(dst.fileno(), ns=(info.st_atime_ns, info.st_mtime_ns))
        os.fsync(dst.fileno())
    return version


def revision(path, copy=None):
    # A replacement can have the same size and a coarse FAT timestamp.
    # Read the metadata and bytes through one descriptor, including when
    # a player moves another save over the slot during publication.
    content = hashlib.sha256()
    with os.fdopen(os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK), "rb") as source:
        info = os.fstat(source.fileno())
        if not stat.S_ISREG(info.st_mode) or info.st_size > MAX_SIZE + 5120:
            raise OSError("expected a regular LAN save")
        for block in iter(lambda: source.read(256 * 1024), b""):
            content.update(block)
            if copy is not None:
                copy.write(block)
        after = os.fstat(source.fileno())
        if after.st_size != info.st_size or after.st_mtime_ns != info.st_mtime_ns:
            raise OSError("LAN save changed while copying")
    return f"{info.st_dev} {info.st_ino} {info.st_mtime_ns} {content.hexdigest()}".encode("ascii")


def matches(marker, path, copied):
    if marker.is_symlink() or path.is_symlink() or not marker.is_file() or not path.is_file():
        return False
    if not copied:
        return os.path.samestat(marker.lstat(), path.lstat())
    with marker.open("rb") as vote:
        return revision(path) in vote.read(512).splitlines()


def publish_copy(path, pending, previous):
    current = copy_save(path, previous) if path.exists() else None
    if current is not None:
        # If the current file is itself awaiting a vote, that vote must
        # recognize its copy too, even after we restore it by renaming.
        older = linked_vote(path.parent, path, "published", True)
        if older:
            with output_file(older, replace=True) as marker:
                marker.write(current + b"\n" + revision(previous))
    with output_file(pending.with_name("copy-published"), replace=False) as marker:
        marker.write(revision(pending))
        marker.flush()
        os.fsync(marker.fileno())
    if current is None:
        move_new(pending, path)
    elif current == revision(path):
        os.replace(pending, path)
    else:
        raise OSError("LAN save changed during publication")


def cancel_copy(path, previous, marker):
    # An outside writer need not hold our directory lock. Claim the name
    # first, then verify what we actually moved. Never overwrite a newcomer.
    held = previous.with_name("withdrawn")
    move_new(path, held)
    if not matches(marker, held, True):
        move_new(held, path)
        return
    if previous.exists():
        try:
            move_new(previous, path)
        except FileExistsError:
            pass  # A different save won the vacant name.
        except OSError:
            move_new(held, path)
            raise
    held.unlink()


def linked_vote(folder, source, name, copied=False):
    # An unfinished publish can be another match's rollback link. The
    # common case (one link) doesn't enumerate any directories.
    info = source.lstat()
    if not stat.S_ISREG(info.st_mode):
        raise OSError("expected a regular LAN save")
    if copied or info.st_nlink > 1:
        for transaction in folder.glob(".pending-*"):
            if transaction.is_symlink():
                continue
            candidate = transaction / ("copy-published" if copied and name == "published" else name)
            try:
                vote, data = (candidate, source) if name == "published" else (source, candidate)
                if matches(vote, data, copied):
                    return candidate
            except (FileNotFoundError, NotADirectoryError):
                continue
    return None


def rotate_backup(backup, previous, copied=False):
    # Other games may still be waiting for a vote. Find the last confirmed
    # predecessor without moving their links or our own rollback copy.
    seen = set()
    source = previous
    while source.exists():
        info = source.lstat()
        key = (info.st_dev, info.st_ino)
        if key in seen:
            raise OSError("cyclic LAN save history")
        seen.add(key)
        older = linked_vote(backup.parent, source, "published", copied)
        if older is None:
            if backup.is_symlink():
                raise OSError("expected a regular LAN save")
            if source == previous:
                os.replace(previous, backup)
            else:
                # The other publisher still needs its own rollback copy.
                temp = previous.parent / "promote"
                if copied:
                    copy_save(source, temp)
                else:
                    os.link(source, temp, follow_symlinks=False)
                try:
                    os.replace(temp, backup)
                finally:
                    temp.unlink(missing_ok=True)
            return
        source = older.parent / "previous"


def lan_publish(operation, path, backup, pending):
    previous = pending.parent / "previous"
    published = pending.parent / "published"
    if operation == "lan-publish":
        if not stat.S_ISREG(pending.lstat().st_mode):
            raise OSError("expected a regular staged save")
        for target in (path, backup):
            if target.is_symlink() or (target.exists() and not target.is_file()):
                raise OSError("expected a regular LAN save")
        try:
            if path.exists():
                os.link(path, previous, follow_symlinks=False)
            os.link(pending, published, follow_symlinks=False)
        except OSError as exc:
            if exc.errno not in (errno.EOPNOTSUPP, errno.EPERM, errno.ENOSYS) or previous.exists():
                raise
            publish_copy(path, pending, previous)
            return 0
        os.replace(pending, path)
        return 0

    copied = any((pending.parent / name).exists() for name in ("copy-published", "copy-confirmed"))
    if copied:
        published = pending.parent / "copy-published"
    if operation == "lan-finish":
        confirmed = pending.parent / ("copy-confirmed" if copied else "confirmed")
        if published.exists():
            os.rename(published, confirmed)
        published = confirmed
    current = matches(published, path, copied)
    if operation == "lan-cancel" and published.exists():
        # If a different game has superseded our write, remove our vote
        # from its rollback chain without touching its live archive.
        target = path if current else linked_vote(path.parent, published, "previous", copied)
        if target is not None:
            if previous.is_symlink():
                raise OSError("expected a regular LAN save")
            if copied and current:
                cancel_copy(path, previous, published)
            elif previous.exists():
                os.replace(previous, target)
            else:
                target.unlink()
    if operation == "lan-finish":
        if current:
            rotate_backup(backup, previous, copied)
        print(f"ra2: saved LAN match to {path}")
    for item in (pending, previous, published):
        item.unlink(missing_ok=True)
    try:
        pending.parent.rmdir()
    except OSError:
        pass
    return 0


if __name__ == "__main__":
    try:
        operation, kind, *names = sys.argv[1:]
        base = slot(kind)
        if operation.startswith("lan-") and len(names) <= 1:
            sys.exit(lan_command(operation, base, names[0] if names else ""))
        if operation in ("list", "list-all") and not names:
            sys.exit(list_slots(base, operation == "list-all"))
        if len(names) > 1:
            raise ValueError("expected one save name")
        target = named_slot(base, names[0]) if names else base
        if operation == "read":
            sys.exit(read(target))
        if operation == "delete":
            if os.environ.get("RA2_CONFIG_READONLY") == "1":
                raise PermissionError("RA2_CONFIG_READONLY=1")
            if not stat.S_ISREG(target.lstat().st_mode):
                raise OSError("expected a regular save file")
            target.unlink()
            sys.exit(0)
        if operation == "write" or (operation == "create" and names):
            sys.exit(write(target, replace=operation == "write"))
        raise ValueError("unknown trial store operation")
    except (BadZipFile, ValueError, RuntimeError, EOFError) as error:
        print(f"ra2: invalid trial save: {error}", file=sys.stderr)
        sys.exit(INCOMPATIBLE)
    except OSError as error:
        print(f"ra2: trial save unavailable: {error}", file=sys.stderr)
        sys.exit(UNAVAILABLE)
