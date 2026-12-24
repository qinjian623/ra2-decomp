#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Build and verify the same portable archive locally and on GitHub Actions.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/../.."

if (( $# > 1 )) || [[ ! ${1:-4} =~ ^[1-9][0-9]*$ ]]; then
    echo "Usage: linux/toolchain/package-ci.sh [compiler-jobs]" >&2
    exit 64
fi
if [[ -e build/dist || -L build/dist ]]; then
    echo "Move the existing build/dist before packaging." >&2
    exit 1
fi
for tool in gio desktop-file-validate ffmpeg; do
    command -v "$tool" >/dev/null || { echo "Missing test dependency: $tool" >&2; exit 1; }
done
linux/build.sh --desktop --jobs "${1:-4}"
if [[ ! -s "${RA2_BUILD_DIR:-build/game32}/menu-font/ra2_glyphs.inc" ]]; then
    echo "Missing Chinese menu font. Install Noto Sans CJK SC, fontconfig and FreeType development files." >&2
    exit 1
fi

stage=$(mktemp -d build/package.XXXXXXXX)
trap 'rm -rf -- "$stage"' EXIT
mkdir "$stage/dist" "$stage/relocated bundle"
python3 -B linux/toolchain/portable.py "$stage/dist/ra2-linux.tar.gz"
tar -xzf "$stage/dist/ra2-linux.tar.gz" -C "$stage/relocated bundle"
python3 -B linux/toolchain/portable_test.py "$stage/relocated bundle/ra2-linux"
(
    cd "$stage/dist"
    sha256sum ra2-linux.tar.gz > SHA256SUMS
    sha256sum -c SHA256SUMS
)
mv -T "$stage/dist" build/dist
