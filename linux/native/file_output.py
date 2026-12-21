# SPDX-License-Identifier: GPL-3.0-or-later
"""Publish complete saves, recordings and pairs of map files on Linux."""
from contextlib import contextmanager, ExitStack
import errno
import os
from pathlib import Path
from tempfile import NamedTemporaryFile


def rename_new(source, target):
    # Some volumes, including exFAT, cannot link two names to an inode.
    # Never try a plain rename: the target may have appeared while writing.
    try:
        import ctypes
        rename = ctypes.CDLL(None, use_errno=True).renameat2
    except (ImportError, AttributeError, OSError):
        return False
    rename.argtypes = (ctypes.c_int, ctypes.c_char_p, ctypes.c_int, ctypes.c_char_p, ctypes.c_uint)
    rename.restype = ctypes.c_int
    at_fdcwd, no_replace = -100, 1  # AT_FDCWD, RENAME_NOREPLACE
    if rename(at_fdcwd, os.fsencode(source), at_fdcwd, os.fsencode(target), no_replace) == 0:
        return True
    code = ctypes.get_errno()
    if code in (errno.ENOSYS, errno.EINVAL, errno.EOPNOTSUPP):
        return False
    raise OSError(code, os.strerror(code), target)


def _publish_new(source, target):
    try:
        os.link(source, target)
    except OSError as error:
        if error.errno not in (errno.EPERM, errno.EOPNOTSUPP, errno.ENOSYS) or not rename_new(source, target):
            raise


def _remove_ours(name, identity):
    try:
        if os.path.samestat(name.lstat(), identity):
            name.unlink()
    except FileNotFoundError:
        pass


@contextmanager
def _pending(target):
    stream = NamedTemporaryFile(dir=target.parent, delete=False)
    with stream:
        name = Path(stream.name)
        identity = os.fstat(stream.fileno())
        try:
            yield stream, name, identity
        finally:
            _remove_ours(name, identity)


@contextmanager
def output_file(path, *, replace=False):
    """Write beside the destination and publish only after a successful close."""
    with _pending(path) as (stream, temp, _):
        with stream:
            yield stream
        if replace:
            os.replace(temp, path)
        else:
            _publish_new(temp, path)


def write_group(files):
    """Stage all files first. If another writer wins, keep their files."""
    with ExitStack() as stack:
        prepared = []
        for target, contents in files:
            stream, temp, identity = stack.enter_context(_pending(target))
            stream.write(contents)
            stream.flush()
            os.fsync(stream.fileno())
            prepared.append((temp, target, identity))
        published = []
        try:
            for temp, target, identity in prepared:
                _publish_new(temp, target)
                published.append((target, identity))
        except OSError:
            for target, identity in published:
                _remove_ours(target, identity)
            raise
