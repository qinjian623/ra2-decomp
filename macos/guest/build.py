#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the read-only Linux boot files used by the macOS app, without root."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import gzip
import hashlib
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from image import Archive  # noqa: E402

DEBIAN = "https://deb.debian.org/debian"
SNAPSHOT = "https://snapshot.debian.org/archive/debian/20261122T000000Z"

# Root names for depmod's dependency graph. virtio_pci, virtio_console, fuse,
# virtiofs and Unix domain sockets are built into both pinned kernels.
MODULES = """virtio_gpu virtio_input virtio_rng virtio_snd virtio_blk
             binfmt_misc evdev xhci_pci usbhid hid_generic hid_apple
             hid_multitouch 9p 9pnet_virtio""".split()
APPLETS = """sh ash awk chvt cmp cpio cut diff egrep fgrep find free grep
              gunzip gzip halt hexdump hostname kill killall less lsmod mdev
              openvt pidof poweroff ps reboot sed strings sysctl tar top
              uname unzip usleep vi which xargs xz zcat""".split()


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as source:
        for data in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(data)
    return digest.hexdigest()


def download(cache, record, mirrors):
    digest, relative, _, _ = record
    dest = cache / Path(relative).name
    if dest.exists():
        if sha256(dest) == digest:
            return dest
        raise ValueError(f"Checksum mismatch in cache: {dest}")
    if not mirrors:
        raise FileNotFoundError(f"Missing cached package: {dest}")
    with TemporaryDirectory(dir=cache) as work:
        partial = Path(work) / dest.name
        for mirror in mirrors:
            result = subprocess.run(["curl", "-fsSL", "--connect-timeout", "12", "--max-time", "300",
                                     "--retry", "1", "-o", partial, mirror.rstrip("/") + "/" + relative])
            if result.returncode == 0 and sha256(partial) == digest:
                partial.replace(dest)
                return dest
    raise RuntimeError(f"No verified copy of {dest.name} found")


def extract(deb, root):
    # Do not run maintainer scripts. QEMU's multi-target package is large:
    # only use the static i386 interpreter, never the other architectures.
    files = []
    if deb.name.startswith("qemu-user_"):
        files = ["./usr/bin/qemu-i386", "./usr/share/doc/qemu-user/"]
    elif deb.name.startswith("pulseaudio_"):
        # Use the ARM kernel's ALSA ioctls in a native server. Include just
        # the output sink and the local Unix protocol, no network listeners.
        files = ["./usr/bin/pulseaudio", "./usr/share/doc/pulseaudio/",
                 "./usr/lib/aarch64-linux-gnu/pulseaudio/libpulsecore-*.so"]
        files.extend("./usr/lib/pulse-*/modules/" + name + ".so" for name in (
            "libalsa-util", "module-alsa-sink", "libprotocol-native", "module-native-protocol-unix",
            "module-suspend-on-idle"))
    elif deb.name.startswith("pulseaudio-utils_"):
        files = ["./usr/bin/pactl", "./usr/share/doc/pulseaudio-utils/"]
    command = ["bsdtar", "-xf", "-", "--no-same-owner", "--no-same-permissions", "-C", root]
    for name in ("man", "locale", "sounds", "info", "lintian", "bash-completion"):
        command += ["--exclude", f"./usr/share/{name}"]
    with subprocess.Popen(["bsdtar", "-xOf", deb, "data.tar.*"], stdout=subprocess.PIPE) as source:
        subprocess.run(command + files, stdin=source.stdout, check=True)
    if source.returncode:
        raise RuntimeError(f"Cannot extract {deb}")


def packages(manifest):
    return [line.split() for line in manifest.read_text().splitlines()
            if line.strip() and not line.startswith("#")]


def ffmpeg_inputs(arch, runtime):
    # Share the exact glibc and GCC runtimes used in the guest. Keep all
    # build headers and static libraries in a separate temporary sysroot.
    inputs = [row for row in packages(HERE / "packages-ffmpeg.txt")
              if row[1].endswith((".orig.tar.xz", "_all.deb", f"_{arch}.deb"))]
    inputs.extend(row for row in runtime if Path(row[1]).name.startswith(("libc6_", "libgcc-s1_")))
    return inputs


def build_ffmpeg(arch, inputs, cache, root, out):
    source, *headers = [cache / Path(row[1]).name for row in inputs]
    script = HERE / "build-ffmpeg.sh"
    version = inputs[0][3]
    print(f"Compiling FFmpeg {version} for {arch}", flush=True)
    with TemporaryDirectory() as work:
        subprocess.run(["bash", script, arch, source, *headers], cwd=work, check=True)
        binary = root / "usr/bin/ffmpeg"
        shutil.copyfile(Path(work) / "obj/ffmpeg", binary)
        binary.chmod(0o755)
        licenses = out / "licenses/FFmpeg"
        licenses.mkdir()
        for name in ("COPYING.LGPLv2.1", "LICENSE.md"):
            shutil.copyfile(Path(work) / f"ffmpeg-{version}" / name, licenses / name)
        for file in (source, script):
            shutil.copyfile(file, licenses / file.name)
        urls = "".join(f"{digest}  {DEBIAN}/{path}\n" for digest, path, _, _ in inputs)
        command = " ".join(file.name for file in (source, *headers))
        (licenses / "BUILD.txt").write_text(
            f"This application includes FFmpeg {version} (https://ffmpeg.org/) as a separate\n"
            "command under the GNU Lesser General Public License version 2.1 or later.\n"
            "The unmodified original source archive is included in this directory.\n\n"
            "To rebuild on Ubuntu 24.04 with libarchive-tools, clang, llvm, lld and make,\n"
            "copy this directory to a writable location. Save each .deb listed below\n"
            "in that copy and verify the SHA-256 digests. Run from the copy:\n\n"
            f"bash {script.name} {arch} {command}\n\n"
            f"Output: obj/ffmpeg\nSHA-256 and download URLs:\n{urls}")


def kernel(root, arch, out):
    image, = (root / "boot").glob("vmlinuz-*")
    release = image.name[len("vmlinuz-"):]
    config = root / "boot" / ("config-" + release)
    required = "BLK_DEV_INITRD RD_GZIP VIRTIO_PCI VIRTIO_CONSOLE DEVTMPFS FUSE_FS VIRTIO_FS UNIX".split()
    required.append("ARM64_4K_PAGES" if arch == "arm64" else "IA32_EMULATION")
    configured = set(config.read_text().splitlines())
    for option in required:
        if f"CONFIG_{option}=y" not in configured:
            raise ValueError(f"{release} requires CONFIG_{option}=y")
    with image.open("rb") as fp:
        header = fp.read(520)
    if arch == "arm64" and header[56:60] != b"ARM\x64":
        raise ValueError("VZLinuxBootLoader requires an uncompressed arm64 Image")
    if arch == "amd64" and header[514:518] != b"HdrS":
        raise ValueError("Expected an x86 bzImage")
    shutil.copyfile(image, out / "Image")
    shutil.copyfile(config, out / "kernel.config")
    shutil.rmtree(root / "boot")

    modules = root / "usr/lib/modules" / release
    depmod = [shutil.which("depmod") or "/usr/sbin/depmod", "-b", root, release]
    subprocess.run(depmod, check=True)
    deps = {}
    names = {}
    for row in (modules / "modules.dep").read_text().splitlines():
        path, requires = row.split(":")
        names[Path(path).name.split(".ko")[0].replace("-", "_")] = path
        deps[path] = requires.split()
    keep = set()
    pending = [names[name] for name in MODULES]
    while pending:
        path = pending.pop()
        if path not in keep:
            keep.add(path)
            pending.extend(deps[path])
    for file in modules.rglob("*.ko*"):
        if file.relative_to(modules).as_posix() not in keep:
            file.unlink()
    # Regenerate all binary maps after pruning. They must not point to drivers
    # that can no longer be loaded in the guest.
    order = modules / "modules.order"
    uncompressed = {path.split(".ko")[0] + ".ko" for path in keep}
    order.write_text("".join(line + "\n" for line in order.read_text().splitlines()
                             if line in uncompressed))
    subprocess.run(depmod, check=True)
    print(f"{release}: kept {len(keep)} modules", flush=True)


def configure(root):
    for applet in APPLETS:
        file = root / "usr/bin" / applet
        if not file.exists():
            file.symlink_to("busybox")
    for directory in ("var/log", "var/cache/fontconfig", "var/lib/xkb", "etc/X11", "mnt"):
        (root / directory).mkdir(parents=True, exist_ok=True)
    (root / "tmp").chmod(0o1777)
    (root / "etc/passwd").write_text("root:x:0:0:root:/root:/bin/sh\n")
    (root / "etc/group").write_text("root:x:0:\ntty:x:5:\naudio:x:29:\nvideo:x:44:\ninput:x:100:\n")
    (root / "etc/hosts").write_text("127.0.0.1 localhost\n")
    (root / "etc/nsswitch.conf").write_text("hosts: files\npasswd: files\ngroup: files\n")
    (root / "etc/mtab").symlink_to("/proc/self/mounts")
    # Xorg uses KMS dumb buffers with AccelMethod=none. No Gallium or GL driver.
    for folder in (root / "usr/lib").glob("*-linux-gnu/gbm"):
        shutil.rmtree(folder)


def notices(root, records, out):
    licenses = out / "licenses"
    licenses.mkdir()
    shutil.copytree(root / "usr/share/common-licenses", licenses / "common-licenses")
    links = set()
    for _, file, source, version in records:
        name = Path(file).name.split("_")[0]
        copyright_file = root / "usr/share/doc" / name / "copyright"
        shutil.copyfile(copyright_file, licenses / (name + ".txt"))
        links.add(f"https://snapshot.debian.org/package/{source}/{version}/")
        if name.startswith("linux-image-"):
            # The signed kernel packaging and the actual kernel sources differ.
            links.add(f"https://snapshot.debian.org/package/linux/{Path(file).name.split('_')[1]}/")
    (licenses / "sources.txt").write_text("".join(url + "\n" for url in sorted(links)))
    shutil.rmtree(root / "usr/share/doc")
    shutil.rmtree(root / "usr/share/common-licenses")


def archive(root, output):
    # The Linux initramfs newc format allows us to create /dev/console without
    # CAP_MKNOD. Stable order, root ownership and no host timestamps.
    with output.open("wb") as raw, gzip.GzipFile("", "wb", 5, fileobj=raw, mtime=0) as stream:
        cpio = Archive(stream)
        for path in sorted(root.rglob("*")):
            mode = path.lstat().st_mode
            if stat.S_ISREG(mode):
                data = path.read_bytes()
            elif stat.S_ISLNK(mode):
                data = os.fsencode(os.readlink(path))
            elif stat.S_ISDIR(mode):
                data = b""
            else:
                raise ValueError(f"Unexpected special file {path}")
            cpio.add(path.relative_to(root), data, mode & ~(stat.S_ISUID | stat.S_ISGID))
        cpio.add("dev/console", b"", stat.S_IFCHR | 0o600, major=5, minor=1)
        cpio.add("dev/null", b"", stat.S_IFCHR | 0o666, major=1, minor=3)
        cpio.add("dev/tty", b"", stat.S_IFCHR | 0o666, major=5, minor=0)
        cpio.finish()


def build(args):
    out = args.output.absolute()
    if out.exists() or out.is_symlink():
        raise FileExistsError(f"Use a new output directory: {out}")
    manifest = HERE / f"packages-{args.arch}.txt"
    records = packages(manifest)
    inputs = ffmpeg_inputs(args.arch, records)
    cache = args.cache.resolve()
    cache.mkdir(parents=True, exist_ok=True)
    mirrors = [] if args.offline else [args.mirror, SNAPSHOT]
    with ThreadPoolExecutor(max_workers=6) as pool:
        files = list(pool.map(lambda row: download(cache, row, mirrors),
                              records + [row for row in inputs if row not in records]))
    debs = files[:len(records)]
    out.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=out.parent) as work:
        root = Path(work) / "root"
        result = Path(work) / "result"
        root.mkdir()
        result.mkdir()
        print(f"Extracting {len(debs)} verified packages", flush=True)
        for file in debs:
            extract(file, root)
        kernel(root, args.arch, result)
        configure(root)
        notices(root, records, result)
        build_ffmpeg(args.arch, inputs, cache, root, result)
        archive(root, result / "rootfs.cpio.gz")
        shutil.copyfile(manifest, result / "packages.txt")
        (result / "SHA256SUMS").write_text("".join(
            f"{sha256(file)}  {file.relative_to(result)}\n"
            for file in sorted(result.rglob("*")) if file.is_file()))
        result.rename(out)
    print(f"{out}: {(out / 'rootfs.cpio.gz').stat().st_size / 2**20:.1f} MiB initramfs")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--arch", choices=("arm64", "amd64"), default="arm64")
    parser.add_argument("--cache", type=Path, default=HERE.parents[1] / "build/mac/debs")
    parser.add_argument("--mirror", default=DEBIAN)
    parser.add_argument("--offline", action="store_true")
    parser.add_argument("output", type=Path)
    os.umask(0o022)
    try:
        build(parser.parse_args())
    except (OSError, ValueError, RuntimeError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"guest: {error}\n")
