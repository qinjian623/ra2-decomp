#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Run on a Mac with Xcode command line tools. No network access required.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd -P)"
if [[ $# -lt 3 || $# -gt 4 ]]; then
    echo "Usage: $0 GUEST_DIR ENGINE.cpio.gz NEW_OUTPUT_DIRECTORY [arm64|x86_64]" >&2
    exit 64
fi
guest=$1
engine=$2
dest=$3
arch=${4:-$(uname -m)}
case "$arch" in
    arm64) kernel=ARM64 ;;
    x86_64) kernel='x86 boot' ;;
    *) echo "Unsupported target: $arch" >&2; exit 1 ;;
esac
if [[ -e "$dest" || -L "$dest" ]]; then
    echo "Output already exists: $dest" >&2
    exit 1
fi
if ! file -b "$guest/Image" | grep -iq "$kernel"; then
    echo "Use a Linux kernel for the target Mac ($arch)." >&2
    exit 1
fi
(cd "$guest" && shasum -a 256 -c --quiet SHA256SUMS)
mkdir -p "$(dirname "$dest")"
work=$(mktemp -d "$(dirname "$dest")/.ra2-build.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
out="$work/package"
app="$out/RA2.app"
res="$app/Contents/Resources"
mkdir -p "$res" "$app/Contents/MacOS"
gzip -t "$engine"
/usr/bin/tar -tf "$engine" > "$work/engine-files"
for name in ra2 linux/toolchain/run.sh build/game32/ra2 build/game32/ra2_bootstrap_test \
            build/linux-deps/multilib/usr/lib32/ld-linux.so.2 licenses/COPYING.md; do
    grep -Fxq "opt/ra2/$name" "$work/engine-files" || {
        echo "Missing engine file: $name" >&2
        exit 1
    }
done
/usr/bin/tar -xf "$engine" -C "$res" --strip-components 2 opt/ra2/licenses
cp "$here/host/Info.plist" "$app/Contents/"
swiftc -O -target "$arch-apple-macos13.0" "$here"/host/*.swift -o "$app/Contents/MacOS/RA2"
mkdir "$work/RA2.iconset"
swift "$here/tools/icon.swift" "$work/RA2.iconset"
iconutil -c icns "$work/RA2.iconset" -o "$res/RA2.icns"
cp "$guest/Image" "$res/"
cp -R "$guest/licenses" "$res/Linux-Licenses"
cp "$guest/packages.txt" "$guest/kernel.config" "$res/"
python3 "$here/image.py" boot "$guest/rootfs.cpio.gz" "$engine" "$res/initrd"
codesign --force --sign - --timestamp=none --entitlements "$here/host/Virtualization.entitlements" "$app"
codesign --verify --strict --verbose=2 "$app"
ditto -c -k --keepParent "$app" "$out/RA2-macOS-$arch.zip"
(cd "$out" && shasum -a 256 "RA2-macOS-$arch.zip" > SHA256SUMS)
mv "$out" "$dest"
echo "$dest/RA2.app"
