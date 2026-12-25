#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Assemble only native executables and explicitly selected resources.
set -euo pipefail
if [[ $# -lt 3 || $# -gt 4 || -z "$1" || -z "$2" || -z "$3" ]]; then
    echo "Usage: $0 DEPS RA2_EXECUTABLE NEW_OUTPUT [STEAM_GAME_DIR]" >&2
    exit 64
fi
here=$(cd "$(dirname "$0")" && pwd -P)
root=$(cd "$here/../.." && pwd -P)
deps=$(cd "$1" && pwd -P)
out=$3
if [[ -e "$out" || -L "$out" ]]; then
    echo "Output already exists: $out" >&2
    exit 1
fi
for exe in "$2" "$deps/ffmpeg/bin/ffmpeg"; do
    if [[ ! -x "$exe" || $(lipo -archs "$exe") != arm64 ]]; then
        echo "Expected an executable for arm64: $exe" >&2
        exit 1
    fi
done
parent=$(dirname "$out")
mkdir -p "$parent"
work=$(mktemp -d "$parent/.ra2-native-package.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
stage="$work/output"
app="$stage/RA2.app"
bin="$app/Contents/MacOS"
res="$app/Contents/Resources"
mkdir -p "$bin" "$res/licenses" "$res/share/ffmpeg" "$work/RA2.iconset"

install -m 0644 "$here/Info.plist" "$app/Contents/Info.plist"
install -m 0755 "$2" "$bin/RA2"
strip -S "$bin/RA2"
install -m 0755 "$deps/ffmpeg/bin/ffmpeg" "$bin/ffmpeg"
install -m 0644 "$root/COPYING.md" "$root/LICENSE" "$root/linux/font/OFL-1.1.txt" "$res/licenses/"
install -m 0644 "$deps/tibsun/LICENSE.md" "$res/licenses/TibSun.md"
install -m 0644 "$deps/sdl3/share/licenses/SDL3/LICENSE.txt" "$res/licenses/SDL3.txt"
ffmpeg="$deps/ffmpeg/share/ffmpeg"
install -m 0644 "$ffmpeg/BUILD.txt" "$ffmpeg/LICENSE.md" "$ffmpeg/COPYING.LGPLv2.1" \
    "$ffmpeg/build-ffmpeg.sh" "$ffmpeg"/ffmpeg_*.orig.tar.xz "$res/share/ffmpeg/"
swift "$here/../tools/icon.swift" "$work/RA2.iconset"
iconutil -c icns "$work/RA2.iconset" -o "$res/RA2.icns"

if [[ $# == 4 ]]; then
    python3 -B "$here/../local_game.py" "$4" "$res/GameData"
    plutil -replace RA2BundledMedia -bool YES "$app/Contents/Info.plist"
    echo "Personal copy with game files. Keep this archive private."
fi
# Sign nested code first, then seal the complete app without VM entitlements.
codesign --force --sign - --timestamp=none "$bin/ffmpeg"
codesign --force --sign - --timestamp=none "$app"
codesign --verify --deep --strict "$app"
archive=RA2-macOS-arm64.zip
ditto -c -k --norsrc --keepParent "$app" "$stage/$archive"
(cd "$stage" && shasum -a 256 "$archive" > SHA256SUMS)
mv "$stage" "$out"
echo "$out/RA2.app"
echo "$out/$archive"
