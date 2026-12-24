#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the per-user portable menu in an isolated desktop directory."""
import json
import os
from pathlib import Path
import resource
import shutil
import signal
import subprocess
import sys
from tempfile import TemporaryDirectory
import time


def check(source, work):
    home, data, trace = work / "用户 目录", work / "个人数据", work / "argv.json"
    home.mkdir()
    env = dict(PATH=os.environ["PATH"], HOME=str(home), XDG_DATA_HOME=str(data),
               XDG_CONFIG_HOME=str(work / "config"), XDG_CACHE_HOME=str(work / "cache"),
               XDG_DATA_DIRS=str(work), XDG_RUNTIME_DIR=str(work), TMPDIR=str(work),
               LC_ALL="C.UTF-8", PYTHONDONTWRITEBYTECODE="1", TRACE=str(trace),
               DBUS_SESSION_BUS_ADDRESS=f"unix:path={work}/no-bus", GIO_USE_VFS="local")
    menu = data / "applications/ra2-decomp-trials.desktop"
    script = Path("linux/toolchain/desktop.py")
    first = work / """中文 组=1 "%f" '空 格' $HOME $(echo x) \\ %U; `echo x` %"""
    second = work / "新位置"
    (first / script.parent).mkdir(parents=True)
    shutil.copyfile(source, first / script)
    for name in ("ra2", "play-river"):
        tool = first / name
        tool.write_text("""#!/usr/bin/env python3
import os, sys, json
from pathlib import Path
trace = Path(os.environ["TRACE"])
tmp = trace.with_suffix(".tmp")
tmp.write_text(json.dumps([os.getcwd(), *sys.argv]))
tmp.replace(trace)
""", encoding="utf-8")
        tool.chmod(0o755)

    def run(root, command, fail=False, before=None):
        result = subprocess.run([sys.executable, root / script, command], cwd=home, env=env,
                                timeout=10, capture_output=True, text=True, preexec_fn=before)
        assert result.returncode == int(fail), (result.stdout, result.stderr)

    gio = shutil.which("gio")

    def launch(path, *words):
        trace.unlink(missing_ok=True)
        if not gio:
            return
        subprocess.run([gio, "launch", path], cwd=home, env=env, check=True, timeout=10)
        deadline = time.monotonic() + 5
        while not trace.exists() and time.monotonic() < deadline:
            time.sleep(0.02)
        actual = json.loads(trace.read_text())
        assert actual == [str(first), *words], actual

    run(first, "remove")
    assert not data.exists()

    # Let the actual installer write eight bytes, then force a short write
    # without affecting this process or any other test.
    def limit_file_size():
        signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
        resource.setrlimit(resource.RLIMIT_FSIZE, (8, 8))

    run(first, "install", fail=True, before=limit_file_size)
    assert not list(menu.parent.iterdir())
    run(first, "install")
    original = menu.read_bytes()
    assert b"MimeType=" not in original and b"Terminal=false" in original
    if shutil.which("desktop-file-validate"):
        subprocess.run(["desktop-file-validate", menu], cwd=home, env=env, check=True, timeout=10)
    launch(menu, "./ra2", "--low-cpu", "--language", "zh")
    # gio launch runs the primary command. Use the action's exact Exec as
    # primary in a disposable copy to check both through GLib's parser.
    main, action = original.decode().split("[Desktop Action River]")
    primary, river = (next(s for s in text.splitlines() if s.startswith("Exec=")) for text in (main, action))
    another = work / "river.desktop"
    another.write_text(main.replace(primary, river).replace("Actions=River;\n", ""), encoding="utf-8")
    launch(another, "./play-river")

    run(first, "install")
    assert menu.read_bytes() == original
    invalid = work / "bad\nExec=false"
    first.rename(invalid)
    run(invalid, "install", fail=True)
    assert menu.read_bytes() == original
    invalid.rename(second)
    run(second, "install")
    updated = menu.read_bytes()
    assert updated != original and str(second).encode() in updated
    (first / script.parent).mkdir(parents=True)
    shutil.copyfile(source, first / script)
    run(first, "remove")
    assert menu.read_bytes() == updated
    run(second, "remove")
    assert not menu.exists()

    for content in (b"[Desktop Entry]\nName=My application\n", updated + b"# My changes\n"):
        menu.write_bytes(content)
        run(second, "install", fail=True)
        run(second, "remove")
        assert menu.read_bytes() == content
    menu.unlink()
    protected = work / "someone.desktop"
    protected.write_bytes(updated)
    menu.symlink_to(protected)
    run(second, "install", fail=True)
    run(second, "remove", fail=True)
    assert menu.is_symlink() and protected.read_bytes() == updated

    env.pop("XDG_DATA_HOME")
    menu = home / ".local/share/applications" / menu.name
    run(second, "install")
    assert menu.read_bytes() == updated
    run(second, "remove")
    assert not menu.exists()
    print("Portable menu install, move, remove and user edits OK")
    if not gio:
        print("Skipping launch arguments: gio is unavailable")
        raise SystemExit(77)
    print("Portable menu launch arguments OK")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2-menu-") as directory:
        check(Path(__file__).with_name("desktop.py").resolve(), Path(directory).resolve())
