#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Prepare native Apple silicon dependencies with macOS 13 as the deployment target."""

import argparse
import json
from pathlib import Path
import platform
import runpy
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
BOOTSTRAP = runpy.run_path(str(ROOT / "linux/toolchain/bootstrap.py"))
SHA256 = BOOTSTRAP["sha256"]
SDL_VERSION = "3.4.22"
SDL_SHA256 = "60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427"
GAME_RC = ROOT / "linux/resources/game.rc"
RESOURCES = ROOT / "src/resources"
MARKER = ".ra2-native-deps.json"


def packages():
    """Use exactly the Wine and TibSun pins from the Linux toolchain."""
    wine, = (p for p in BOOTSTRAP["packages"]("system") if p[0].startswith("wine-"))
    tibsun, = (p for p in BOOTSTRAP["packages"]("system") if p[3] == "tibsun")
    name = f"SDL3-{SDL_VERSION}.tar.gz"
    sdl = (name, SDL_SHA256, [
        f"https://github.com/libsdl-org/SDL/releases/download/release-{SDL_VERSION}/{name}",
        f"https://www.libsdl.org/release/{name}",
    ], "sdl3", [])
    # Reuse just the original FFmpeg source, never any guest runtime packages.
    lines = (HERE.parent / "guest/packages-ffmpeg.txt").read_text().splitlines()
    (digest, path, _, _), = (s.split() for s in lines if " ffmpeg " in s and not s.startswith("#"))
    ffmpeg = (Path(path).name, digest, [f"https://deb.debian.org/debian/{path}"], "ffmpeg", [])
    return {"wine": wine, "tibsun": tibsun, "sdl": sdl, "ffmpeg": ffmpeg}


def tool(name, *alternatives):
    for command in (name, *alternatives, f"/opt/homebrew/bin/{name}", f"/usr/local/bin/{name}"):
        executable = shutil.which(command)
        if executable:
            return executable
    raise RuntimeError(f"Missing {name}. See dependencies.sh --help.")


def extract(archive, dest, *members):
    dest.mkdir(parents=True)
    args = ["-xf", archive, "--no-same-owner", "-C", dest, *members]
    if archive.suffix != ".zst":
        subprocess.run(["/usr/bin/tar", *args], check=True)
        return
    # Apple's bsdtar often lacks Zstandard. Prefer a full libarchive build,
    # otherwise stream the package through the zstd command without installing it.
    for path in ("/opt/homebrew/opt/libarchive/bin/bsdtar",
                 "/usr/local/opt/libarchive/bin/bsdtar", "bsdtar"):
        tar = shutil.which(path)
        if tar and "zstd" in subprocess.check_output([tar, "--version"], text=True):
            subprocess.run([tar, *args], check=True)
            return
    args[1] = "-"
    with subprocess.Popen([tool("zstd"), "-dc", archive], stdout=subprocess.PIPE) as decoder:
        try:
            subprocess.run(["/usr/bin/tar", *args], stdin=decoder.stdout, check=True)
        finally:
            decoder.stdout.close()
        if decoder.wait():
            raise RuntimeError(f"Could not decompress {archive}")


def windows_headers(archive, dest):
    extract(archive, dest, "--strip-components=4", "usr/include/wine/windows")


def resources(args, windows, output, scratch):
    if args.resources:
        shutil.copyfile(args.resources, output)
    else:
        rc = args.llvm_rc or tool("llvm-rc", "/opt/homebrew/opt/llvm/bin/llvm-rc",
                                  "/usr/local/opt/llvm/bin/llvm-rc")
        subprocess.run([rc, "/X", "/C", "1252", "/I", windows, "/I", RESOURCES,
                        "/FO", output, GAME_RC], check=True)
    # The engine also uses this parser. Reject a truncated or unrelated .res.
    subprocess.run([sys.executable, "-B", GAME_RC.with_name("embed.py"),
                    output, scratch / "gamemd.inc"], check=True)


def compile_dialogs(args):
    """Compile the platform-independent dialogs without a Mac or the full toolchain."""
    output = args.compile_dialogs.absolute()
    if output.exists() or output.is_symlink():
        raise RuntimeError(f"Choose a new output file: {output}")
    cache = args.cache.resolve()
    if not args.offline:
        cache.mkdir(parents=True, exist_ok=True)
    wine = BOOTSTRAP["fetch"](packages()["wine"], cache, args.offline)
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent, prefix=".ra2-dialogs-") as tmp:
        scratch = Path(tmp)
        windows_headers(wine, scratch / "windows")
        resources(args, scratch / "windows", scratch / "gamemd.res", scratch)
        (scratch / "gamemd.res").rename(output)
    print(f"Compiled dialogs: {output}")


def share_metal_objects(src):
    # Private properties of the pinned, statically linked renderer. SDL owns
    # both objects. Publishing borrowed pointers avoids depending on the layout
    # of SDL_Renderer/Texture or on non-public Objective-C selectors.
    metal = src / "src/render/metal/SDL_render_metal.m"
    text = metal.read_text()
    for assignment, props, key, obj in (
        ("data.mtlcmdqueue = mtlcmdqueue;", "SDL_GetRendererProperties(renderer)",
         "ra2.metal.queue", "mtlcmdqueue"),
        ("texturedata.mtltexture = mtltexture;", "SDL_GetTextureProperties(texture)",
         "ra2.metal.texture", "mtltexture"),
    ):
        if text.count(assignment) != 1:
            raise RuntimeError(f"Unexpected SDL Metal renderer at {assignment}")
        text = text.replace(assignment, assignment +
                            f'\n        SDL_SetPointerProperty({props}, "{key}", (__bridge void *){obj});')
    metal.write_text(text)


def build_sdl(archive, scratch, prefix):
    src = scratch / "SDL"
    obj = scratch / "SDL-build"
    extract(archive, src, "--strip-components=1")
    share_metal_objects(src)
    cmake = tool("cmake")
    subprocess.run([
        cmake, "-S", src, "-B", obj, "-G", "Ninja", f"-DCMAKE_MAKE_PROGRAM={tool('ninja')}",
        "-DCMAKE_OSX_ARCHITECTURES=arm64", "-DCMAKE_OSX_DEPLOYMENT_TARGET=13.0",
        "-DCMAKE_BUILD_TYPE=Release", f"-DCMAKE_INSTALL_PREFIX={prefix}", "-DCMAKE_INSTALL_LIBDIR=lib",
        "-DSDL_INSTALL=ON", "-DSDL_RELOCATABLE=ON", "-DSDL_SHARED=OFF", "-DSDL_STATIC=ON",
        "-DSDL_METAL=ON", "-DSDL_RENDER_METAL=ON", "-DSDL_TEST_LIBRARY=OFF",
        "-DSDL_TESTS=OFF", "-DSDL_EXAMPLES=OFF",
    ], check=True)
    config = (obj / "include-config-release/build_config/SDL_build_config.h").read_text().splitlines()
    for feature in ("SDL_VIDEO_METAL", "SDL_VIDEO_RENDER_METAL"):
        if f"#define {feature} 1" not in config:
            raise RuntimeError(f"SDL did not enable {feature}")
    subprocess.run([cmake, "--build", obj, "--parallel", "4"], check=True)
    subprocess.run([cmake, "--install", obj], check=True)
    arch = subprocess.check_output(["lipo", "-archs", prefix / "lib/libSDL3.a"], text=True)
    if arch.strip() != "arm64":
        raise RuntimeError(f"Unexpected SDL3 architecture: {arch.strip()}")


def inputs(args, pins):
    paths = [Path(__file__).resolve(), HERE / "build-ffmpeg.sh", GAME_RC,
             RESOURCES / "gamemd.rc", RESOURCES / "resource_ids.h", GAME_RC.with_name("embed.py")]
    values = {p[0]: p[1] for p in pins.values()}
    values.update({str(p.relative_to(ROOT)): SHA256(p) for p in paths})
    if args.resources:
        values["precompiled"] = SHA256(args.resources)
    return values


def outputs(directory, ffmpeg):
    required = [
        "windows/windows.h", "windows/winresrc.h", "windows/ddraw.h", "tibsun/LICENSE.md",
        "tibsun/code/always.h", "tibsun/code/blowfish.cpp", "tibsun/code/wolapi/wolapi_i.c",
        "gamemd.res", "sdl3/include/SDL3/SDL.h", "sdl3/lib/libSDL3.a",
        "sdl3/lib/cmake/SDL3/SDL3Config.cmake", "sdl3/share/licenses/SDL3/LICENSE.txt",
        "ffmpeg/bin/ffmpeg", "ffmpeg/share/ffmpeg/BUILD.txt", "ffmpeg/share/ffmpeg/LICENSE.md",
        "ffmpeg/share/ffmpeg/COPYING.LGPLv2.1", "ffmpeg/share/ffmpeg/build-ffmpeg.sh",
        f"ffmpeg/share/ffmpeg/{ffmpeg}",
    ]
    return {name: SHA256(directory / name) for name in required}


def prepare(args):
    cache = args.cache.resolve()
    pins = packages()
    if not args.download_only:
        out = args.deps.absolute()
        if out.is_symlink() or cache == out.resolve() or out.resolve() in cache.parents:
            raise RuntimeError("Choose a non-symlink output directory separate from the download cache")
        manifest = {"inputs": inputs(args, pins)}
        if out.exists() and any(out.iterdir()):
            marker = out / MARKER
            if marker.is_file():
                manifest["outputs"] = outputs(out, pins["ffmpeg"][0])
                if json.loads(marker.read_text()) == manifest:
                    print(f"Already prepared: {out}")
                    return
            raise RuntimeError(f"Different or incomplete dependencies in {out}. Choose an empty directory.")
        if platform.system() != "Darwin" or platform.machine() not in ("arm64", "x86_64"):
            raise RuntimeError("Build on macOS, or use --download-only to prepare the cache.")
    if not args.offline:
        cache.mkdir(parents=True, exist_ok=True)
    archives = {key: BOOTSTRAP["fetch"](pkg, cache, args.offline) for key, pkg in pins.items()}
    print(f"Verified all source archives in {cache}", flush=True)
    if args.download_only:
        return

    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out.parent, prefix=".ra2-deps-") as tmp:
        scratch = Path(tmp)
        stage = scratch / "deps"
        windows_headers(archives["wine"], stage / "windows")
        extract(archives["tibsun"], stage / "tibsun", *pins["tibsun"][4])
        resources(args, stage / "windows", stage / "gamemd.res", scratch)
        build_sdl(archives["sdl"], scratch, stage / "sdl3")
        # Give the standalone script a verified local archive so --offline
        # builds never require network access, including during FFmpeg setup.
        sources = stage / "ffmpeg/share/ffmpeg"
        sources.mkdir(parents=True)
        shutil.copyfile(archives["ffmpeg"], sources / archives["ffmpeg"].name)
        subprocess.run(["bash", HERE / "build-ffmpeg.sh", stage / "ffmpeg"], check=True)
        manifest["outputs"] = outputs(stage, pins["ffmpeg"][0])
        (stage / MARKER).write_text(json.dumps(manifest, sort_keys=True, indent=2) + "\n")
        stage.rename(out)
    print(f"Prepared: {out}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(
        prog="bash macos/native/dependencies.sh", description=__doc__,
        epilog="Requires Python 3.9+, Apple Command Line Tools, CMake, Ninja, zstd or libarchive "
               "with zstd support, and llvm-rc unless --resources is given. --download-only and "
               "--compile-dialogs also work on Linux without the Apple tools.")
    parser.add_argument("deps", nargs="?", type=Path, help="Empty or previously prepared output directory")
    parser.add_argument("--cache", type=Path, default=ROOT / "build/linux-downloads",
                        help="Archive cache (default: build/linux-downloads)")
    parser.add_argument("--offline", action="store_true", help="Use only the verified archive cache")
    task = parser.add_mutually_exclusive_group()
    task.add_argument("--download-only", action="store_true", help="Fill or verify the cache without building")
    task.add_argument("--compile-dialogs", type=Path, metavar="FILE",
                      help="Only build gamemd.res from the dialog sources and pinned Wine headers")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--resources", type=Path, metavar="FILE", help="Use precompiled gamemd.res")
    mode.add_argument("--llvm-rc", metavar="PATH", help="Resource compiler (default: PATH or Homebrew LLVM)")
    args = parser.parse_args()
    if args.compile_dialogs and (args.deps or args.resources):
        parser.error("--compile-dialogs cannot be combined with a dependency directory or --resources")
    if not (args.download_only or args.compile_dialogs or args.deps):
        parser.error("provide a dependency directory, --compile-dialogs FILE or --download-only")
    try:
        if args.compile_dialogs:
            compile_dialogs(args)
        else:
            prepare(args)
    except (OSError, RuntimeError, ValueError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"dependencies: {exc}\n")
