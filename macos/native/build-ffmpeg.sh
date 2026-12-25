#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Build the separate Bink decoder used by linux/movie/decoder.cpp.
set -euo pipefail

if [[ $# != 1 || -z "$1" ]]; then
    echo "Usage: bash build-ffmpeg.sh <out-dir>" >&2
    exit 2
fi
# Use only macOS and Xcode Command Line Tools, even on a Homebrew machine.
export PATH=/usr/bin:/bin:/usr/sbin:/sbin LC_ALL=C MACOSX_DEPLOYMENT_TARGET=13.0
if [[ $(uname -s) != Darwin ]]; then
    echo "Build the arm64 decoder on macOS." >&2
    exit 1
fi

source_dir=$(cd "$(dirname "$0")" && pwd -P)
mkdir -p "$1"
out=$(cd "$1" && pwd -P)
work=$(mktemp -d "$out/.ffmpeg-build.XXXXXX")
trap 'rm -rf "$work"' EXIT

version=7.1.5
archive=ffmpeg_7.1.5.orig.tar.xz
sha=de668509caf9e35e3cd162473441fdb29538c6d96ed080292b3cf9e6fc5d558f
url="https://deb.debian.org/debian/pool/main/f/ffmpeg/$archive"
share="$out/share/ffmpeg"
# The bundled source and script are sufficient for an offline rebuild.
for cached in "$source_dir/$archive" "$share/$archive" "$source_dir/../../build/mac/debs/$archive"; do
    if [[ -f "$cached" ]]; then
        cp "$cached" "$work/$archive"
        break
    fi
done
cd "$work"
if [[ ! -f "$archive" ]]; then
    curl --fail --location --proto '=https' --retry 3 --output "$archive" "$url"
fi
printf '%s  %s\n' "$sha" "$archive" | shasum -a 256 -c -
tar -xf "$archive"
cd "ffmpeg-$version"
./configure --prefix=/usr --enable-cross-compile --arch=aarch64 --target-os=darwin \
    --cc='clang -target arm64-apple-macos13.0' --host-cc=clang \
    --disable-everything --disable-autodetect --enable-static --disable-shared \
    --disable-network --disable-debug --disable-doc --disable-ffplay --disable-ffprobe \
    --disable-avdevice --disable-postproc --enable-small \
    --enable-decoder=bink,binkaudio_dct,binkaudio_rdft --enable-demuxer=bink \
    --enable-protocol=file,subfile,pipe --enable-encoder=rawvideo,pcm_s16le \
    --enable-muxer=rawvideo,pcm_s16le --enable-filter=scale,aresample
grep -Fxq '#define FFMPEG_LICENSE "LGPL version 2.1 or later"' config.h
grep -Fxq '#define CONFIG_NETWORK 0' config.h
for component in BINK_DECODER BINKAUDIO_DCT_DECODER BINKAUDIO_RDFT_DECODER BINK_DEMUXER \
                 FILE_PROTOCOL SUBFILE_PROTOCOL PIPE_PROTOCOL RAWVIDEO_ENCODER PCM_S16LE_ENCODER \
                 RAWVIDEO_MUXER PCM_S16LE_MUXER SCALE_FILTER ARESAMPLE_FILTER; do
    grep -Fxq "#define CONFIG_$component 1" config_components.h || {
        echo "Missing FFmpeg component: $component" >&2
        exit 1
    }
done
make -s -j4 ffmpeg
codesign --force --sign - ./ffmpeg
[[ $(lipo -archs ./ffmpeg) == arm64 ]]
otool -L ./ffmpeg | awk 'NR > 1 && $1 !~ /^\/(usr\/lib|System\/Library)\// {
    print "Unexpected FFmpeg dependency: " $1 > "/dev/stderr"
    exit 1
}'
if [[ $(uname -m) == arm64 ]]; then ./ffmpeg -version; fi

mkdir -p "$out/bin" "$share"
install -m 0644 "$work/$archive" LICENSE.md COPYING.LGPLv2.1 "$share/"
if [[ "$source_dir" != "$share" ]]; then
    install -m 0755 "$source_dir/build-ffmpeg.sh" "$share/"
fi
cat > "$share/BUILD.txt" <<NOTICE
This application runs FFmpeg $version (https://ffmpeg.org/) as a separate
command, under the GNU Lesser General Public License version 2.1 or later.
The unmodified upstream source and this build script are included here.
The FFmpeg libraries are linked statically into the ffmpeg command.

Source: $url
SHA-256: $sha

To rebuild offline on Apple silicon with macOS 13 or later and Xcode
Command Line Tools, run this command from a copy of this directory.

    bash build-ffmpeg.sh ./rebuilt

The result is rebuilt/bin/ffmpeg. The application uses ffmpeg beside the
engine executable. Build flags are listed in build-ffmpeg.sh.
NOTICE
install -m 0755 ./ffmpeg "$out/bin/ffmpeg"
