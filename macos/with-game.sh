#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Add the player's installation to a *copy* of the app, preserving the original.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd -P)"
if [[ $# -ne 3 ]]; then
    echo "Usage: $0 RA2.app GAME_DIRECTORY NEW_OUTPUT_DIRECTORY" >&2
    exit 64
fi
source_app=$1
media=$2
dest=$3
if [[ -e "$dest" || -L "$dest" ]]; then
    echo "Output already exists: $dest" >&2
    exit 1
fi
codesign --verify --strict "$source_app"
info="$source_app/Contents/Info.plist"
identifier=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$info")
if [[ "$identifier" == org.ra2-decomp.native ]]; then
    [[ $(/usr/libexec/PlistBuddy -c 'Print :RA2BundledMedia' "$info") == false ]] || {
        echo "This app already contains game data." >&2
        exit 1
    }
elif [[ "$identifier" != org.ra2-decomp.player ||
        $(/usr/libexec/PlistBuddy -c 'Print :RA2BundledMedia' "$info") != true ]]; then
    echo "This app does not support bundled game data. Use the current Mac build." >&2
    exit 1
fi
arch=$(lipo -archs "$source_app/Contents/MacOS/RA2")
case "$arch" in arm64|x86_64) ;; *) echo "Unsupported target: $arch" >&2; exit 1 ;; esac
mkdir -p "$(dirname "$dest")"
work=$(mktemp -d "$(dirname "$dest")/.ra2-local.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
out="$work/package"
mkdir "$out"
app="$out/RA2.app"
ditto "$source_app" "$app"
python3 "$here/local_game.py" "$media" "$app/Contents/Resources/GameData"
if [[ "$identifier" == org.ra2-decomp.native ]]; then
    plutil -replace RA2BundledMedia -bool YES "$app/Contents/Info.plist"
    codesign --force --sign - --timestamp=none "$app"
else
    codesign --force --sign - --timestamp=none --entitlements "$here/host/Virtualization.entitlements" "$app"
fi
codesign --verify --strict --verbose=2 "$app"
if [[ $(uname -m) = "$arch" ]]; then
    "$app/Contents/MacOS/RA2" --check-install
    "$app/Contents/MacOS/RA2" --check-original
fi
ditto -c -k --norsrc --keepParent "$app" "$out/RA2-macOS-$arch.zip"
(cd "$out" && shasum -a 256 "RA2-macOS-$arch.zip" > SHA256SUMS)
mv "$out" "$dest"
echo "Personal copy with game files: $dest/RA2.app"
