#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Add or remove this portable copy's menu entry for the current user."""
import argparse
import fcntl
import os
from pathlib import Path
import stat
from tempfile import NamedTemporaryFile


NAME = "ra2-decomp-trials.desktop"


def menu_file():
    data = Path(os.environ.get("XDG_DATA_HOME", ""))
    if not data.is_absolute():
        home = Path(os.environ.get("HOME", ""))
        if not home.is_absolute():
            raise ValueError("需要绝对路径 HOME 或 XDG_DATA_HOME")
        data = home / ".local/share"
    return data / "applications" / NAME


def quoted_path(path):
    # Desktop files unescape the string before parsing quoted Exec arguments.
    # %% denotes a literal percent even before a field letter like f or U.
    quoted = "".join("\\" + c if c in ('"', '\\', '$', '`') else c for c in str(path))
    return '"' + quoted.replace("\\", "\\\\").replace("%", "%%") + '"'


def entry(root):
    if not root.is_absolute() or any(ord(c) < 32 for c in str(root)):
        raise ValueError("便携包路径不能包含换行或控制字符")
    directory = str(root).replace("\\", "\\\\")
    # GLib checks argv[0] before expanding %% field escapes. Give env the
    # installation path as one argument and run a fixed relative command.
    command = f"/usr/bin/env -C {quoted_path(root)}"
    return f"""[Desktop Entry]
Type=Application
Name=RA2 Linux Trials
Name[zh]=RA2 Linux 演练
Icon=applications-games
Terminal=false
Categories=Game;StrategyGame;
Path={directory}
Exec={command} ./ra2 --low-cpu --language zh
Actions=River;
X-RA2-Portable=1

[Desktop Action River]
Name=Alder Crossing
Name[zh]=河谷交锋
Exec={command} ./play-river
""".encode("utf-8")


def current(path):
    try:
        fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    except FileNotFoundError:
        return None
    with os.fdopen(fd, "rb") as source:
        info = os.fstat(fd)
        if not stat.S_ISREG(info.st_mode) or info.st_uid != os.getuid() or info.st_size > 65536:
            raise ValueError(f"保留已有文件 {path}")
        return source.read(65537)


def managed(data):
    # Accept a moved installation only when the whole old file still matches
    # what we generated. Never run or open a path read from the desktop file.
    text = data.decode("utf-8")
    folder = next((s[5:] for s in text.split("\n") if s.startswith("Path=")), "")
    root = Path(folder.replace("\\\\", "\\"))
    return root.is_absolute() and data == entry(root)


def update(root, path, install):
    expected = entry(root)
    if install:
        for name in ("ra2", "play-river"):
            program = root / name
            if not program.is_file() or not os.access(program, os.X_OK):
                raise ValueError(f"找不到可执行文件 {program}")
        path.parent.mkdir(parents=True, exist_ok=True)
    elif not path.parent.exists():
        return False
    # Serialize installs and removals from different copies of the package.
    lock = os.open(path.parent, os.O_RDONLY | os.O_DIRECTORY)
    try:
        fcntl.flock(lock, fcntl.LOCK_EX)
        old = current(path)
        if not install:
            if old != expected:
                return False
            path.unlink()
        elif old != expected:
            if old is not None and not managed(old):
                raise ValueError(f"保留已修改或同名的菜单文件 {path}")
            temp = NamedTemporaryFile(dir=path.parent, delete=False)
            try:
                with temp:
                    temp.write(expected)
                # Publish only after close succeeds. Keep exclusive creation
                # on first install if another program created the entry meanwhile.
                if old is None:
                    os.link(temp.name, path)
                else:
                    os.replace(temp.name, path)
            finally:
                Path(temp.name).unlink(missing_ok=True)
        else:
            return False
        return True
    finally:
        os.close(lock)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("install", "remove"))
    args = parser.parse_args()
    try:
        destination = menu_file()
        install = args.command == "install"
        changed = update(Path(__file__).resolve().parents[2], destination, install)
        result = ("已安装" if install else "已移除") if changed else "未更改"
        print(f"{result} {destination}")
    except (OSError, ValueError) as exc:
        parser.exit(1, f"ra2: {exc}\n")
