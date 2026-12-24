#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Verify the fully packaged boot files without starting the VM."""
import argparse
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

from build import HERE, MODULES, download, ffmpeg_inputs, packages, sha256


def check_cache():
    with TemporaryDirectory() as tmp:
        cache = Path(tmp)
        item = cache / "sample.deb"
        item.write_bytes(b"example")
        record = sha256(item), "pool/main/s/sample/sample.deb", "sample", "1"
        if download(cache, record, []) != item:
            raise RuntimeError("Offline read did not return the checked file")
        item.write_bytes(b"changed")
        for expected in (ValueError, FileNotFoundError):
            try:
                download(cache, record, [])
            except expected:
                item.unlink(missing_ok=True)
            else:
                raise RuntimeError("Bad or missing package accepted in offline mode")


def check_ffmpeg(guest, arch):
    binary = subprocess.check_output(["bsdtar", "-xOf", guest / "rootfs.cpio.gz", "usr/bin/ffmpeg"])
    # ELF64, little endian, e_machine = EM_AARCH64 or EM_X86_64.
    machine = {"arm64": 183, "amd64": 62}[arch]
    if not binary.startswith(b"\x7fELF\x02\x01") or int.from_bytes(binary[18:20], "little") != machine:
        raise ValueError(f"Expected native {arch} FFmpeg")

    licenses = guest / "licenses/FFmpeg"
    inputs = ffmpeg_inputs(arch, packages(guest / "packages.txt"))
    digest, path, _, _ = inputs[0]
    if sha256(licenses / Path(path).name) != digest:
        raise ValueError("Bundled FFmpeg source differs from the pinned release")
    if (licenses / "build-ffmpeg.sh").read_bytes() != (HERE / "build-ffmpeg.sh").read_bytes():
        raise ValueError("Bundled FFmpeg build script differs from the one in this checkout")
    for name in ("COPYING.LGPLv2.1", "LICENSE.md"):
        if not (licenses / name).read_bytes():
            raise ValueError(f"Empty FFmpeg notice: {name}")
    instructions = (licenses / "BUILD.txt").read_text()
    for digest, path, _, _ in inputs:
        if digest not in instructions or path not in instructions:
            raise ValueError(f"Missing FFmpeg build input: {path}")


def check_package(guest):
    subprocess.run(["sha256sum", "--quiet", "-c", "SHA256SUMS"], cwd=guest, check=True)
    manifest = (guest / "packages.txt").read_bytes()
    arch, = [arch for arch in ("arm64", "amd64")
             if (HERE / f"packages-{arch}.txt").read_bytes() == manifest]
    initramfs = guest / "rootfs.cpio.gz"
    listing = subprocess.check_output(["bsdtar", "-tf", initramfs], text=True).splitlines()
    files = set(listing)
    if len(listing) != len(files):
        raise ValueError("Duplicate archive member")
    required = {
        "dev/console", "dev/null", "dev/tty", "bin", "sbin", "lib",
        "usr/sbin/modprobe", "usr/lib/xorg/Xorg", "usr/share/alsa/alsa.conf",
        "usr/lib/xorg/modules/drivers/modesetting_drv.so",
        "usr/lib/xorg/modules/input/evdev_drv.so", "usr/share/X11/xkb/rules/evdev",
    }
    required.update("usr/bin/" + name for name in
                    "sh busybox python3 ffmpeg xrandr xdpyinfo xinput xdotool xsetroot xkbcomp "
                    "matchbox-window-manager mount findmnt taskset sha256sum".split())
    arm_tools = {"usr/bin/qemu-i386", "usr/bin/pulseaudio", "usr/bin/pactl"}
    plugins = {Path(item).name for item in files
               if item.startswith("usr/lib/pulse-") and "/modules/" in item and item.endswith(".so")}
    if arch == "arm64":
        required.update(arm_tools)
        if plugins != {"libalsa-util.so", "module-alsa-sink.so", "libprotocol-native.so",
                       "module-native-protocol-unix.so", "module-suspend-on-idle.so"}:
            raise ValueError(f"Unexpected PulseAudio modules: {sorted(plugins)}")
    elif arm_tools & files or plugins:
        raise ValueError("Unexpected arm64 dependencies in amd64 guest")
    if required - files:
        raise ValueError(f"Missing guest files: {sorted(required - files)}")

    check_ffmpeg(guest, arch)
    index, = [p for p in files if p.endswith("/modules.dep")]
    base = Path(index).parent
    deps = subprocess.check_output(["bsdtar", "-xOf", initramfs, index], text=True)
    modules = set()
    for row in deps.splitlines():
        name, paths = row.split(":")
        modules.add(Path(name).name.split(".ko")[0].replace("-", "_"))
        for path in [name, *paths.split()]:
            if str(base / path) not in files:
                raise ValueError(f"Missing module dependency: {path}")
    if set(MODULES) - modules:
        raise ValueError(f"Missing device drivers: {sorted(set(MODULES) - modules)}")
    print(f"{arch}: checksum, native FFmpeg, initramfs contents and {len(modules)} modules OK")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("guest", type=Path, nargs="+")
    check_cache()
    for guest in parser.parse_args().guest:
        check_package(guest)
