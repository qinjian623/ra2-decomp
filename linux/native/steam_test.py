#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Find local Steam installations using only synthetic, read-only libraries."""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


def snapshot(root):
    def entry(path):
        st = path.lstat()
        content = os.readlink(path) if path.is_symlink() else path.read_bytes() if path.is_file() else None
        return st.st_mode, st.st_mtime_ns, content
    return {p: entry(p) for p in [root, *root.rglob("*")]}


def check(exe, root):
    home, data, config, cwd = (root / s for s in ("临时 用户", "共享 数据", "配置", "工作目录"))
    for folder in (home, data, config, cwd):
        folder.mkdir()

    def run(data_home, *games):
        # Do not inherit the desktop session, XDG overrides or Steam variables.
        env = dict(HOME=str(home), XDG_DATA_HOME=str(data_home), XDG_CONFIG_HOME=str(config),
                   LC_ALL="C.UTF-8", PATH=os.defpath)
        modes = {p: p.stat().st_mode for p in [root, *root.rglob("*")] if not p.is_symlink()}
        try:
            for path, mode in modes.items():
                path.chmod(mode & ~0o222)
            before = snapshot(root)
            result = subprocess.run([exe, "--find-game"], cwd=cwd, env=env, timeout=10,
                                    capture_output=True, encoding="utf-8")
            assert before == snapshot(root), "discovery modified the temporary installation"
        finally:
            for path, mode in modes.items():
                path.chmod(mode)
        assert result.returncode == (0 if games else 1), result
        assert "Sanitizer" not in result.stderr and "runtime error:" not in result.stderr, result
        assert sorted(result.stdout.splitlines()) == sorted(str(p.resolve()) for p in games), result

    run(data)
    steam = data / "Steam"
    apps = steam / "steamapps"
    apps.mkdir(parents=True)
    folders = apps / "libraryfolders.vdf"

    def library(path, name="游戏 目录", app="2229850", *, create=True, filename="2229850"):
        directory = path / "steamapps"
        (directory / "common").mkdir(parents=True, exist_ok=True)
        game = directory / "common" / name
        if create:
            game.mkdir(parents=True, exist_ok=True)
        manifest = directory / f"appmanifest_{filename}.acf"
        manifest.write_text('// "installdir" "Ignore me"\n"aPpStAtE"\n{\n'
                            f'  "APPID" "{app}" // app number\n  "InstallDir" "{name}"\n}}\n',
                            encoding="utf-8")
        return game

    # Real directories behind invalid declarations catch accidental resolution
    # against cwd, matching unrelated manifests, and accepting nested names.
    library(cwd / "相对库")
    library(root / "错编号", app="2229851")
    library(root / "错文件", filename="2229851")
    library(root / "未安装", create=False)
    library(root / "子目录", name="Nested/Game")
    library(root / "上级", name="../Outside")
    library(root / "绝对", name=str(root / "绝对目录"))
    for name, broken in (("损坏", '"AppState" { "appid" "2229850" "installdir" "游戏 目录"'),
                         ("错节", '"Other" { "appid" "2229850" "installdir" "游戏 目录" }')):
        library(root / name)
        (root / name / "steamapps/appmanifest_2229850.acf").write_text(broken, encoding="utf-8")
    ignored = root / "不应发现"
    library(ignored)
    invalid = ["相对库", *(root / name for name in
                         ("错编号", "错文件", "未安装", "子目录", "上级", "绝对", "损坏", "错节"))]
    entries = "".join(f'  "{i}" {{ "path" "{p}" }}\n' for i, p in enumerate(invalid, 1))
    folders.write_text(f'"libraryfolders" {{\n{entries}  // "10" "{ignored}"\n}}\n', encoding="utf-8")
    run(data)

    direct = library(steam, "本机游戏")
    modern, legacy = root / "第二个 库", root / "旧 库"
    second, third = library(modern), library(legacy)
    alias = root / "副本"
    alias.symlink_to(modern, target_is_directory=True)
    folders.write_text(f'''// Libraries
"LiBrArYFoLdErS"
{{
  "0" {{ "path" "{steam}" }}
  "1" {{ "label" "Library 1" "PaTH" "{modern}" "apps" {{ "2229850" "1" }} }}
  "2" "{legacy}"
  "3" "{modern}"
  "4" {{ "path" "{alias}" }}
  // "5" "{ignored}"
}}
''', encoding="utf-8")
    run(data, direct, second, third)

    # A damaged additional library index must not hide the primary library.
    folders.write_text(f'"libraryfolders" {{ "1" {{ "path" "{ignored}"', encoding="utf-8")
    run(data, direct)
    default_data = home / ".local/share"
    regular = library(default_data / "Steam")
    hidden = library(home / ".steam/steam")
    debian = library(home / ".steam/debian-installation")
    snap = library(home / "snap/steam/common/.local/share/Steam")
    flatpak = library(home / ".var/app/com.valvesoftware.Steam/.local/share/Steam")
    run(default_data, regular, hidden, debian, snap, flatpak)
    if sys.platform == "darwin":
        native = library(home / "Library/Application Support/Steam")
        run(default_data, regular, hidden, debian, snap, flatpak, native)


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 steam ") as temp:
        check(Path(sys.argv[1]).resolve(strict=True), Path(temp).resolve())
