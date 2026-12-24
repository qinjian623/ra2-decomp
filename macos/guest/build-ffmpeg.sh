#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Run in an empty directory with the verified files listed in BUILD.txt.
set -euo pipefail
case "$1" in
    arm64) cpu=aarch64 ;;
    amd64) cpu=x86_64 ;;
    *) echo "Unsupported FFmpeg target: $1" >&2; exit 1 ;;
esac
bsdtar -xf "$2" --no-same-owner
shift 2
mkdir sysroot obj
for deb in "$@"; do
    bsdtar -xOf "$deb" 'data.tar.*' | bsdtar -xf - --no-same-owner -C sysroot
done
ln -s usr/lib sysroot/lib
if [[ -d sysroot/usr/lib64 ]]; then ln -s usr/lib64 sysroot/lib64; fi

# Link the FFmpeg libraries into a standalone command. Only the guest's
# existing C runtime and loader are needed at run time.
cd obj
triple=$cpu-linux-gnu
../ffmpeg-*/configure --prefix=/usr --arch="$cpu" --target-os=linux --enable-cross-compile \
    "--cc=clang --target=$triple --sysroot=../sysroot --gcc-install-dir=../sysroot/usr/lib/gcc/$triple/14" \
    --host-cc=clang --extra-ldflags=-fuse-ld=lld --ar=llvm-ar --nm=llvm-nm \
    --ranlib=llvm-ranlib --strip=llvm-strip --disable-everything --disable-autodetect \
    --disable-network --disable-debug --disable-doc --disable-ffplay --disable-ffprobe \
    --disable-avdevice --disable-postproc --disable-x86asm --enable-small \
    --enable-decoder=bink,binkaudio_dct,binkaudio_rdft --enable-demuxer=bink \
    --enable-protocol=file,subfile,pipe --enable-encoder=rawvideo,pcm_s16le \
    --enable-muxer=rawvideo,pcm_s16le --enable-filter=scale,aresample
grep -Fxq '#define FFMPEG_LICENSE "LGPL version 2.1 or later"' config.h
make -s -j4 ffmpeg
