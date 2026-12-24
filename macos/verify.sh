#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Verify the ZIP as downloaded, including its nested files and entitlements.
set -euo pipefail
if [[ $# -lt 2 || $# -gt 3 || ( ${3:-} != "" && ${3:-} != "--self-test" && ${3:-} != "--public" ) ]]; then
    echo "Usage: $0 PACKAGE_DIR arm64|x86_64 [--self-test | --public]" >&2
    exit 64
fi
package=$1
arch=$2
archive="$package/RA2-macOS-$arch.zip"
(cd "$package" && shasum -a 256 -c SHA256SUMS)
work=$(mktemp -d "${TMPDIR:-/tmp}/ra2 check.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
ditto -x -k "$archive" "$work"
app="$work/RA2.app"
exe="$app/Contents/MacOS/RA2"
res="$app/Contents/Resources"
plutil -lint "$app/Contents/Info.plist"
test "$(/usr/libexec/PlistBuddy -c 'Print :RA2BundledMedia' "$app/Contents/Info.plist")" = true
test "$(lipo -archs "$exe")" = "$arch"
codesign --verify --strict --verbose=2 "$app"
codesign --display --entitlements - --xml "$app" > "$work/entitlements.plist"
test "$(/usr/libexec/PlistBuddy -c 'Print :com.apple.security.virtualization' "$work/entitlements.plist")" = true
for name in Image initrd RA2.icns licenses/COPYING.md Linux-Licenses/sources.txt Linux-Licenses/FFmpeg/BUILD.txt; do
    test -s "$res/$name"
done
if [[ ${3:-} == "--public" && ( -e "$res/GameData" || -L "$res/GameData" ) ]]; then
    echo "Refusing to publish an app that includes a player's installation." >&2
    exit 1
fi
if [[ $(uname -m) == "$arch" ]]; then
    "$exe" --help
fi
if [[ ${3:-} == "--self-test" ]]; then
    test "$(uname -m)" = "$arch"
    if [[ -d "$res/GameData" ]]; then
        "$exe" --check-install
    fi
    "$exe" --self-test
fi
echo "$archive: extracted app checks passed"
