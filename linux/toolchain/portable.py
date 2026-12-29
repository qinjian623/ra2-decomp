#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Pack an existing Linux build and the pinned i386 runtime for a local move."""
import argparse
import ast
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile

sys.dont_write_bytecode = True
from bootstrap import desktop_files, fetch, packages, sha256  # noqa: E402

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
PROGRAMS = ("ra2", "ra2-preview", "ra2_bootstrap_test")
BOT_FILES = ("__init__.py", "fixtures.py", "ra2_env.py", "demo.py", "scout.py", "train_scout.py",
             "replay.py", "replay.template.html", "README.md",
             "skirmish/__init__.py", "skirmish/__main__.py", "skirmish/game.py", "skirmish/benchmark.py",
             "skirmish/rl.py", "skirmish/features.py", "skirmish/journal.py", "skirmish/watch.py", "skirmish/watch.html",
             "skirmish/commander.py", "skirmish/economy.py", "skirmish/tactics.py",
             "skirmish/operations.py", "skirmish/support.py", "skirmish/mining.py", "skirmish/maneuvers.py",
             "skirmish/rendezvous.py", "skirmish/volley.py",
             "skirmish/runner.py", "skirmish/example.py", "skirmish/pyproject.toml",
             "skirmish/video.py", "skirmish/README.md")
PROFILES = ("x11", "pipewire", "desktop")
LAUNCHER = """#!/bin/sh
set -eu
root=$(dirname -- "$(readlink -f -- "$0")")
export RA2_BUILD_DIR="$root/build/game32"
export RA2_LINUX_DEPS="$root/build/linux-deps"
export PYTHONDONTWRITEBYTECODE=1 PYTHONNOUSERSITE=1
export SDL_APP_ID="${SDL_APP_ID:-ra2-decomp-trials}"
case "${1-}" in
    --bot|--bot-skirmish|--watch-skirmish|--bot-replay|--train-scout)
        # Keep paths relative to the caller. Only training and JPEG capture
        # need packages installed in the active Python environment.
        flags=-IBS
        case "$1" in
            --bot) module=linux.ai.demo ;;
            --bot-skirmish)
                # A custom --engine must choose its own binary and loader.
                unset RA2_BUILD_DIR RA2_LINUX_DEPS
                for opt in "$@"; do
                    if [ "$opt" = --record-screen ]; then flags=-IB; fi
                done
                module=linux.ai.skirmish ;;
            --bot-replay) module=linux.ai.replay ;;
            --watch-skirmish) module=linux.ai.skirmish.watch ;;
            --train-scout) module=linux.ai.train_scout; flags=-IB ;;
        esac
        shift
        exec python3 "$flags" -c '
import runpy, sys
sys.path.insert(0, sys.argv.pop(1))
runpy.run_module(sys.argv.pop(1), run_name="__main__", alter_sys=True)
' "$root" "$module" "$@"
        ;;
    --install-desktop|--remove-desktop)
        command=${1#--}
        shift
        exec python3 -I -B "$root/linux/toolchain/desktop.py" "${command%-desktop}" "$@"
        ;;
esac
exec "$root/linux/toolchain/run.sh" "$@"
"""


RIVER = """#!/bin/sh
set -eu
root=$(dirname -- "$(readlink -f -- "$0")")
exec "$root/ra2" --low-cpu --language zh --mission-test --river "$@"
"""


def copy(src, dst, executable=False):
    if src.is_symlink() or not src.is_file():
        raise RuntimeError(f"Expected a regular file: {src}")
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(src, dst)
    dst.chmod(0o755 if executable else 0o644)


def trial_scripts():
    # Only follow named local imports, including those inside individual game
    # modes. The store is launched as a subprocess, never imported by the trial.
    folders = ("native", "font", "map/tiles", "map/voxel", ".")
    todo = [ROOT / "linux/native" / name for name in ("mission_test.py", "trial_store.py", "zip_maps.py")]
    seen = set()
    while todo:
        path = todo.pop()
        if path in seen:
            continue
        seen.add(path)
        yield path
        for node in ast.walk(ast.parse(path.read_bytes(), filename=str(path))):
            if isinstance(node, ast.ImportFrom) and node.module:
                modules = [node.module]
            elif isinstance(node, ast.Import):
                modules = [item.name for item in node.names]
            else:
                continue
            for module in modules:
                for folder in folders:
                    source = ROOT / "linux" / folder / (module + ".py")
                    if source.is_file():
                        todo.append(source)
                        break


def runtime(cache, profile, temp, destination):
    # Only use archives whose names and hashes match bootstrap's package list.
    # Neither the installed SDK nor the user's library search path is copied.
    notices = destination / "licenses"
    inventory = []
    for package in packages(profile):
        filename, digest, urls, group, _ = package
        if group == "tibsun":
            archive = fetch(package, cache, True)
            with tarfile.open(archive) as sources:
                license_file = sources.extractfile(filename.removesuffix(".tar.gz") + "/LICENSE.md")
                (notices / "TibSun.md").write_bytes(license_file.read())
            inventory.append(f"{filename}\n{urls[0]}\nSHA256 {digest}\nTibSun.md\n")
            continue
        if not filename.startswith("lib32-"):
            continue
        archive = fetch(package, cache, True)
        subprocess.run(["bsdtar", "-xf", archive, "--no-same-owner", "-C", temp,
                        ".PKGINFO", "usr"], check=True)
        info = (temp / ".PKGINFO").read_text(encoding="utf-8")
        fields = [line for line in info.splitlines()
                  if line.startswith(("pkgname = ", "pkgver = ", "url = ", "license = "))]
        inventory.append(f"{filename}\n{urls[0]}\nSHA256 {digest}\n" + "\n".join(fields) + "\n")
    files = temp / "usr/share/licenses"
    for path in files.rglob("*"):
        if path.is_file() and not path.is_symlink():
            copy(path, notices / "arch" / path.relative_to(files))
    (notices / "dependencies.txt").write_text("\n".join(inventory), encoding="utf-8")


def needed(elf):
    with elf.open("rb") as f:
        header = f.read(20)
    if header[:6] != b"\x7fELF\x01\x01" or header[18:20] != b"\x03\x00":
        raise RuntimeError(f"Not an i386 ELF file: {elf}")
    output = subprocess.check_output(["readelf", "-d", elf], env=dict(os.environ, LC_ALL="C"))
    return set(re.findall(r"\(NEEDED\).*?\[(.+?)\]", output.decode()))


def libraries(destination, source, profile):
    if profile == "desktop":
        desktop_files(source)
    pending = {"ld-linux.so.2"}
    for name in PROGRAMS:
        pending.update(needed(destination / "build/game32" / name))
    include = False
    for line in (HERE / "runtime.txt").read_text().splitlines():
        if line.startswith("["):
            include = PROFILES.index(line[1:-1]) <= PROFILES.index(profile)
        elif include:
            pending.update(line.partition("#")[0].split())
    target = destination / "build/linux-deps/multilib/usr/lib32"
    copied = set()
    while pending:
        name = pending.pop()
        if name in copied:
            continue
        if Path(name).is_absolute() or ".." in Path(name).parts:
            raise RuntimeError(f"Unsupported library name: {name}")
        path = (source / name).resolve(strict=True)
        if source not in path.parents:
            raise RuntimeError(f"Library outside the pinned packages: {name}")
        pending.update(needed(path))
        # Flatten SONAME symlinks so nothing links outside the moved tree.
        copy(path, target / name, True)
        copied.add(name)
    if profile == "desktop":
        copy(source / "mesa.json", target / "mesa.json")
    return len(copied)


def anonymous(member):
    member.uid = member.gid = 0
    member.uname = member.gname = ""
    return member


def package(args):
    output = args.output.absolute()
    if output.exists() or output.is_symlink():
        raise RuntimeError(f"Refusing to overwrite {output}")
    if not output.name.endswith(".tar.gz"):
        raise RuntimeError("Choose an output name ending in .tar.gz")
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent.resolve()) as tmp:
        work = Path(tmp)
        destination = work / "ra2-linux"
        for name in PROGRAMS:
            copy(args.build / name, destination / "build/game32" / name, True)
        for track in ("TRIAL01.WAV", "TRIAL02.WAV"):
            path = Path("trial-score") / track
            copy(args.build / path, destination / "build/game32" / path)
        for path in trial_scripts():
            copy(path, destination / path.relative_to(ROOT))
        # The trial scripts already include the ground exercise generators.
        # Do not package local recordings, checkpoints or development files.
        for name in BOT_FILES:
            copy(ROOT / "linux/ai" / name, destination / "linux/ai" / name)
        for path in ("LICENSE", "COPYING.md", "linux/font/OFL-1.1.txt"):
            copy(ROOT / path, destination / "licenses" / Path(path).name)
        copy(HERE / "run.sh", destination / "linux/toolchain/run.sh", True)
        copy(HERE / "low_cpu.py", destination / "linux/toolchain/low_cpu.py")
        copy(HERE / "desktop.py", destination / "linux/toolchain/desktop.py")
        copy(HERE / "portable.md", destination / "README.md")
        with (destination / "README.md").open("a", encoding="utf-8") as guide:
            guide.write("\n## 离线机器人\n\n运行 `./ra2 --bot-skirmish --game-dir DIR`，让脚本在原版地图上"
                        "按原版规则对战游戏自带的“疯狂”电脑（最高难度）。"
                        "请将 `DIR` 换成自己已安装的《尤里的复仇》1.001 目录。"
                        "加上 `--record battle.jsonl` 记录对局。另开终端运行 "
                        "`./ra2 --watch-skirmish battle.jsonl --open` 在浏览器中观战。"
                        "选图、录像和脚本用法见[原版遭遇战说明](linux/ai/skirmish/README.md)。\n\n"
                        "运行 `./ra2 --bot` 可用 Python 标准库完成一局双人基地战演练。"
                        "演练使用生成的地图和规则，无需安装原版游戏。"
                        "装好 Gymnasium 和 NumPy 后，运行 `./ra2 --train-scout --output scout-run` "
                        "训练侦察策略，结果保存在当前目录下新建的 `scout-run` 里。"
                        "命令参数和 Python 接口见[机器人说明](linux/ai/README.md)。\n")
        guide = destination / "linux/native/scenarios.md"
        guide.write_text((ROOT / "linux/native/scenarios.md").read_text(encoding="utf-8")
                         .replace("linux/toolchain/run.sh", "./ra2")
                         .replace("--game-dir linux/examples", "--game-dir examples")
                         .replace("(../examples/", "(../../examples/"), encoding="utf-8")
        for name in ("outpost.map", "harbour.map", "sentry.map", "training.map", "escort.map", "relief.map"):
            copy(ROOT / "linux/examples" / name, destination / "examples" / name)
        subprocess.run([sys.executable, "-B", ROOT / "linux/native/rover_model.py",
                        destination / "examples/rover"], check=True)
        subprocess.run([sys.executable, "-B", ROOT / "linux/native/outpost_art.py",
                        destination / "examples/buildings"], check=True)
        subprocess.run([sys.executable, "-B", ROOT / "linux/native/unit_art.py",
                        destination / "examples/units"], check=True)
        subprocess.run([sys.executable, "-B", ROOT / "linux/native/sample_art.py",
                        destination / "examples/combined"], check=True)
        subprocess.run([sys.executable, "-B", ROOT / "linux/native/bridge_sample.py",
                        destination / "examples/river"], check=True)
        for name, script in (("ra2", LAUNCHER), ("play-river", RIVER)):
            launcher = destination / name
            launcher.write_text(script)
            launcher.chmod(0o755)
        runtime(args.cache, args.profile, work, destination)
        count = libraries(destination, work / "usr/lib32", args.profile)
        checks = [f"{sha256(p)}  {p.relative_to(destination)}\n"
                  for p in sorted(destination.rglob("*")) if p.is_file()]
        (destination / "SHA256SUMS").write_text("".join(checks))
        archive = work / "bundle.tar.gz"
        with tarfile.open(archive, "w:gz", compresslevel=3) as bundle:
            bundle.add(destination, arcname=destination.name, filter=anonymous)
        os.link(archive, output)
    print(f"{output} ({output.stat().st_size / 2**20:.1f} MiB, {count} i386 libraries and plugins)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--build", type=Path, default=Path(os.environ.get("RA2_BUILD_DIR", ROOT / "build/game32")))
    parser.add_argument("--cache", type=Path, default=ROOT / "build/linux-downloads")
    parser.add_argument("--profile", choices=PROFILES, default="desktop")
    try:
        package(parser.parse_args())
    except (OSError, RuntimeError, subprocess.CalledProcessError, tarfile.TarError) as exc:
        parser.exit(1, f"portable: {exc}\n")
