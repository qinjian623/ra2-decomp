#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Verify the archive as delivered, independent of the original build paths.
set -euo pipefail
if [[ $# != 2 || ( "$2" != --public && "$2" != --private ) ]]; then
    echo "Usage: $0 OUTPUT_DIR --public|--private" >&2
    exit 64
fi
here=$(cd "$(dirname "$0")" && pwd -P)
out=$(cd "$1" && pwd -P)
archive=RA2-macOS-arm64.zip
expected=$(cat "$out/SHA256SUMS")
actual=$(cd "$out" && shasum -a 256 "$archive")
if [[ "$expected" != "$actual" ]]; then
    echo "Invalid SHA256SUMS for $archive" >&2
    exit 1
fi
python3 -B - "$out/$archive" "$2" <<'PY'
from pathlib import PurePosixPath
import hashlib
import re
import stat
import sys
import zipfile

# Only ship the selected native resources. Check the ZIP before extracting it.
private = sys.argv[2] == "--private"
root = "RA2.app/Contents/"
media = root + "Resources/GameData/"
ffmpeg = "Resources/share/ffmpeg/"
required = {
    "Info.plist", "_CodeSignature/CodeResources", "MacOS/RA2", "MacOS/ffmpeg",
    "Resources/RA2.icns",
    *("Resources/licenses/" + name for name in
      ("COPYING.md", "LICENSE", "TibSun.md", "SDL3.txt", "OFL-1.1.txt")),
    *(ffmpeg + name for name in
      ("BUILD.txt", "LICENSE.md", "COPYING.LGPLv2.1", "build-ffmpeg.sh")),
}
has_media = False
with zipfile.ZipFile(sys.argv[1]) as package:
    source = None
    for entry in package.infolist():
        name = entry.filename
        parts = PurePosixPath(name).parts
        if (not name.startswith("RA2.app/") or ".." in parts or "\\" in name
                or stat.S_ISLNK(entry.external_attr >> 16)):
            raise SystemExit(f"Unexpected ZIP entry: {name}")
        if not private and "gamedata" in (part.casefold() for part in parts):
            raise SystemExit("Public archives must not contain a player installation")
        if entry.is_dir():
            continue
        if private and name.startswith(media):
            has_media = True
            continue
        if not name.startswith(root) or entry.file_size == 0:
            raise SystemExit(f"Unexpected or empty ZIP entry: {name}")
        path = name[len(root):]
        # Inspect only our code. The player's original files are opaque.
        if path in ("MacOS/RA2", "MacOS/ffmpeg") and b"/Users/" in package.read(entry):
            raise SystemExit(f"Local build path in {name}")
        if path in required:
            required.remove(path)
        elif source is None and re.fullmatch(ffmpeg + r"ffmpeg_[0-9.]+\.orig\.tar\.xz", path):
            source = name
        else:
            raise SystemExit(f"Unexpected ZIP entry: {name}")
    if required:
        raise SystemExit(f"Missing files: {sorted(required)}")
    if private and not has_media:
        raise SystemExit("Private archives must include GameData")
    if not source:
        raise SystemExit("Missing FFmpeg source archive")
    digest = hashlib.sha256(package.read(source)).hexdigest()
    if f"SHA-256: {digest}" not in package.read(root + ffmpeg + "BUILD.txt").decode().splitlines():
        raise SystemExit("Incorrect FFmpeg source checksum")
PY
work=$(mktemp -d "${TMPDIR:-/tmp}/RA2 native check.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
ditto -x -k "$out/$archive" "$work"
app="$work/RA2.app"
bin="$app/Contents/MacOS"
res="$app/Contents/Resources"
info="$app/Contents/Info.plist"
plutil -lint "$info"
bundle_property() { /usr/libexec/PlistBuddy -c "Print :$1" "$info"; }
[[ $(bundle_property CFBundleIdentifier) == org.ra2-decomp.native ]]
[[ $(bundle_property CFBundleExecutable) == RA2 && $(bundle_property LSMinimumSystemVersion) == 13.0 ]]
codesign --verify --deep --strict --verbose=2 "$app"
codesign --display --entitlements - --xml "$app" >"$work/entitlements.plist"
if grep -q 'com.apple.security.virtualization' "$work/entitlements.plist"; then
    echo "Unexpected virtualization entitlement" >&2
    exit 1
fi
for exe in "$bin/RA2" "$bin/ffmpeg"; do
    [[ -x "$exe" && $(lipo -archs "$exe") == arm64 ]]
    codesign --verify --strict "$exe"
    otool -l "$exe" | awk '$1 == "minos" && $2 == "13.0" { ok = 1 } END { exit !ok }'
    otool -L "$exe" | awk 'NR > 1 && ($1 !~ /^\/(usr\/lib|System\/Library)\// ||
                              $1 ~ /\/(Virtualization|Hypervisor)\.framework\//) {
        print "Unexpected dynamic dependency: " $1 > "/dev/stderr"
        exit 1
    }'
done
if [[ "$2" == --private ]]; then
    [[ $(bundle_property RA2BundledMedia) == true && -d "$res/GameData" ]]
    python3 -B "$here/../local_game.py" "$res/GameData"
else
    [[ $(bundle_property RA2BundledMedia) == false && ! -e "$res/GameData" && ! -L "$res/GameData" ]]
fi
if [[ $(uname -m) != arm64 ]]; then
    echo "$out/$archive: arm64 archive, signatures and dependencies verified ($2)."
    echo "Runtime checks require Apple silicon and were not run on this host."
    exit 0
fi
"$bin/ffmpeg" -hide_banner -decoders >"$work/decoders"
for name in binkvideo binkaudio_dct binkaudio_rdft; do
    grep -qw "$name" "$work/decoders"
done

# Keep test preferences and saves separate from any installed copy.
mkdir -p "$work/player" "$work/tmp"
cd "$work"
export HOME="$work/player" TMPDIR="$work/tmp"
unset XDG_CONFIG_HOME XDG_DATA_HOME RA2_FFMPEG
"$bin/RA2" --version
if [[ "$2" == --private ]]; then
    "$bin/RA2" --check-install
    # Also check the statically linked SDL queue and the menu's RGB565
    # texture in a freshly extracted build. Earlier binaries lack this flag.
    if [[ $(bundle_property CFBundleVersion) -ge 2 ]]; then
        "$bin/RA2" --self-test --verify-metal
    else
        "$bin/RA2" --self-test
    fi
fi
if [[ $(bundle_property CFBundleVersion) -ge 3 ]]; then
    check_invalid_args() {
        local rc=0
        "$bin/RA2" "$@" >"$work/invalid.log" 2>&1 || rc=$?
        if [[ "$rc" -ne 64 ]]; then
            echo "Expected invalid test arguments to be rejected: $*" >&2
            exit 1
        fi
    }
    check_invalid_args --self-test --test-frames 2
    check_invalid_args --play-campaign ALL1 --self-test --test-frames 0
    check_invalid_args --play-campaign ALL1 --self-test --test-frames 1x
    check_invalid_args --play-campaign ALL1 --self-test --test-frames -1
    check_invalid_args --test-skirmish 8 --test-resolution 800x601
    check_invalid_args --self-test --verify-metal --cpu-render
    if [[ $(bundle_property CFBundleVersion) -ge 4 ]]; then
        check_invalid_args --choose-game --game-dir .
        check_invalid_args --choose-game --self-test
        check_invalid_args --choose-game --check-install
        check_invalid_args --game-dir ""
        if [[ $(bundle_property CFBundleVersion) -ge 6 ]]; then
            check_invalid_args --game-dir . --bot-skirmish --seed -1
            check_invalid_args --game-dir . --bot-skirmish --follow ""
            if [[ $(bundle_property CFBundleVersion) -ge 7 ]]; then
                check_invalid_args --game-dir . --bot-skirmish --reuse --peer 0 1
                check_invalid_args --game-dir . --bot-skirmish --screen-fd -1
            fi
            # The protocol must use only the explicit path, even in a personal copy.
            rc=0
            "$bin/RA2" --game-dir "$work/tmp" --bot-skirmish --list-maps >"$work/bot.log" 2>&1 || rc=$?
            [[ "$rc" == 1 ]]
            grep -qF 'missing RA2MD.MIX' "$work/bot.log"
            if [[ "$2" == --private ]]; then
                python3 -B - "$bin/RA2" "$res/GameData" <<'PY'
import json
import subprocess
import sys

output = subprocess.check_output(
    [sys.argv[1], "--game-dir", sys.argv[2], "--bot-skirmish", "--list-countries"],
    stdin=subprocess.DEVNULL, text=True, timeout=90)
catalog = [json.loads(row[len("@SKIRMISH "):]) for row in output.splitlines() if row.startswith("@SKIRMISH ")]
if len(catalog) != 1 or not isinstance(catalog[0], list) or not catalog[0]:
    raise SystemExit("Missing skirmish country list")
PY
            fi
        fi
        if [[ "$2" == --public ]]; then
            # On a fresh system CLI checks must fail promptly, without a picker.
            rc=0
            "$bin/RA2" --check-install >"$work/empty.log" 2>&1 || rc=$?
            [[ "$rc" == 1 ]]
            grep -qF 'no complete Steam 1.001 installation found' "$work/empty.log"
        fi
    fi
fi
echo "$out/$archive: extracted app checks passed ($2)"
