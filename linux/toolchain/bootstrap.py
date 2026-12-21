#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Prepare pinned Linux i386 dependencies without changing the host or the VC6 tree."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
BUILD = HERE.parents[1] / "build"
PACKAGES = HERE / "packages.txt"
GROUPS = {
    "system": {"engine"},
    "x11": {"engine", "multilib"},
    "pipewire": {"engine", "multilib", "audio"},
    "desktop": {"engine", "multilib", "audio", "desktop"},
}
REQUIRED = {
    "engine": ("engine/usr/bin/uasm", "engine/usr/include/wine/windows/windows.h",
               "tibsun/code/always.h", "tibsun/code/blowfish.cpp", "tibsun/code/wolapi/wolapi_i.c"),
    "multilib": ("multilib/usr/lib32/ld-linux.so.2", "multilib/usr/lib32/libSDL3.so.0"),
    "audio": ("multilib/usr/lib32/libpipewire-0.3.so.0",),
    "desktop": ("multilib/usr/lib32/libwayland-client.so.0", "multilib/usr/lib32/mesa.json",
                "multilib/usr/lib32/libasound.so.2", "multilib/usr/lib32/libpulse.so.0",
                "multilib/usr/lib32/libpulsecommon-17.0.so"),
}
# Keep in sync with tools/setup_toolchain.sh.
TIBSUN = "dbfbfbfaac40364ce7e1cd8fad7bcade5c6fb0d4"
TIBSUN_SHA256 = "88095f365abcc805e2b628b0280f7d5d374f300e7b8ec9ea91ddf5cfcc8b3f48"

# Clang needs the GCC startup objects and C++ headers, not the GCC executables.
GCC = "usr/lib/gcc/x86_64-pc-linux-gnu/16"
MEMBERS = {
    "gcc": ["usr/include/c++", f"{GCC}/crtbegin.o", f"{GCC}/32"],
    "glibc": ["usr/include"],
    "linux-api-headers": ["usr/include"],
    "lib32-glibc": ["--exclude", "usr/lib32/locale", "usr/include/gnu", "usr/lib32"],
    "lib32-icu": ["usr/lib32/libicuuc.so*", "usr/lib32/libicudata.so*"],
    "lib32-libdecor": ["usr/lib32/libdecor-0.so*"],
    "sdl3": ["usr/include/SDL3"],
    "wine": ["usr/include/wine"],
    "uasm": ["usr/bin/uasm"],
}


def packages(profile):
    for line in PACKAGES.read_text().splitlines():
        if not line or line.startswith("#"):
            continue
        repo, package, filename, digest, group = line.split()
        if group not in GROUPS[profile]:
            continue
        if group != "engine":
            group = "multilib"
        path = f"{repo}/os/x86_64/{filename}"
        sources = [
            f"https://archive.archlinux.org/packages/{package[0]}/{package}/{filename}",
            f"https://geo.mirror.pkgbuild.com/{path}",
            f"https://stable-mirror.omarchy.org/{path}",
        ]
        yield filename, digest, sources, group, MEMBERS.get(package, ["usr/lib32"])
    yield (f"TibSun-{TIBSUN}.tar.gz", TIBSUN_SHA256,
           [f"https://codeload.github.com/OpenTS-Developers/TibSun/tar.gz/{TIBSUN}"],
           "tibsun", ["--strip-components", "1"])


def manifest(selected):
    return "".join(f"{p[1]}\n" for p in selected).encode("ascii")


def compatible(output, requested):
    marker = output / ".ra2-deps"
    if marker.is_symlink() or not marker.is_file():
        return False
    # Accept exactly a known package list, including an installed desktop
    # configuration when a caller only needs X11. Never trust arbitrary extras.
    installed = marker.read_bytes()
    for profile, groups in GROUPS.items():
        if groups >= GROUPS[requested] and installed == manifest(packages(profile)):
            return all((output / path).is_file() for group in groups for path in REQUIRED[group])
    return False


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as data:
        for block in iter(lambda: data.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def fetch(package, cache, offline):
    filename, expected, urls, _, _ = package
    archive = cache / filename
    if archive.exists():
        if not archive.is_file() or sha256(archive) != expected:
            raise RuntimeError(f"SHA-256 mismatch in cache (left unchanged): {archive}")
        return archive
    if offline:
        raise RuntimeError(f"Not cached: {archive}")
    with tempfile.NamedTemporaryFile(dir=cache) as tmp:
        for url in urls:
            print(f"Downloading {url}", flush=True)
            result = subprocess.run(
                ["curl", "--proto", "=https", "--fail", "--location", "--silent", "--show-error",
                 "--connect-timeout", "10", "--max-time", "300", "--output", tmp.name, url])
            path = Path(tmp.name)
            if not result.returncode and sha256(path) == expected:
                # Link atomically without replacing anything already in the cache.
                try:
                    os.link(path, archive)
                except FileExistsError:
                    if sha256(archive) != expected:
                        raise RuntimeError(f"SHA-256 mismatch in cache: {archive}") from None
                return archive
        raise RuntimeError(f"No download matched SHA-256 {expected} for {filename}")


def desktop_files(lib):
    # The host's EGL vendor list may only include 64-bit drivers.
    vendor = {"file_format_version": "1.0.0", "ICD": {"library_path": "libEGL_mesa.so.0"}}
    (lib / "mesa.json").write_text(json.dumps(vendor) + "\n")
    # libpulse's RUNPATH points to the system's /usr/lib32/pulseaudio.
    # Also make the pinned helper available on the local loader path.
    helper = Path("pulseaudio/libpulsecommon-17.0.so")
    if not (lib / helper).is_file():
        raise RuntimeError(f"Missing PulseAudio helper: {helper}")
    (lib / helper.name).symlink_to(helper)


def prepare(args):
    output = args.output.absolute()
    cache = args.cache.absolute()
    if output.is_symlink():
        raise RuntimeError(f"Refusing to replace symlink: {output}")
    if output.exists() and (not output.is_dir() or any(output.iterdir())):
        if compatible(output, args.profile):
            print(f"Already prepared: {output}")
            return
        raise RuntimeError(f"Refusing to replace {output}. Choose a new --output directory.")
    if not shutil.which("bsdtar"):
        raise RuntimeError("bsdtar (libarchive with zstd support) is required")
    if cache == output or output in cache.parents:
        raise RuntimeError("The download cache must be outside the output directory")
    output.parent.mkdir(parents=True, exist_ok=True)
    if not args.offline:
        cache.mkdir(parents=True, exist_ok=True)
    selected = list(packages(args.profile))
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        stage = Path(tmp) / "deps"
        for package in selected:
            archive = fetch(package, cache, args.offline)
            _, _, _, group, members = package
            dest = stage / group
            dest.mkdir(parents=True, exist_ok=True)
            subprocess.run(["bsdtar", "-xf", archive, "--no-same-owner", "-C", dest,
                            *members], check=True)
        if args.profile == "desktop":
            desktop_files(stage / "multilib/usr/lib32")
        (stage / ".ra2-deps").write_bytes(manifest(selected))
        stage.rename(output)
    print(f"Prepared: {output}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=BUILD / "linux-deps")
    parser.add_argument("--cache", type=Path, default=BUILD / "linux-downloads")
    parser.add_argument("--offline", action="store_true", help="Only use verified cached archives")
    mode = parser.add_mutually_exclusive_group()
    parser.set_defaults(profile="x11")
    mode.add_argument("--system-multilib", action="store_const", dest="profile", const="system",
                      help="Use host -m32 and SDL3. Only fetch Wine headers, UASM and TibSun.")
    mode.add_argument("--desktop", action="store_const", dest="profile", const="desktop",
                      help="Add i386 Wayland, Mesa, PipeWire, PulseAudio and ALSA for run.sh")
    mode.add_argument("--pipewire", action="store_const", dest="profile", const="pipewire",
                      help="Add i386 PipeWire audio to the X11 libraries without installing Mesa")
    try:
        prepare(parser.parse_args())
    except (OSError, RuntimeError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"bootstrap: {exc}\n")
