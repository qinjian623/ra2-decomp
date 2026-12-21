#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Usage: run.sh [--low-cpu] [ra2|ra2-preview] [program arguments...]
set -eu

script=$(readlink -f -- "$0")
root=$(dirname -- "$script")/../..
if [ "${1-}" = --low-cpu ]; then
    shift
    exec python3 "$root/linux/toolchain/low_cpu.py" "$script" "$@"
fi
build=${RA2_BUILD_DIR:-"$root/build/game32"}
deps=${RA2_LINUX_DEPS:-"$root/build/linux-deps"}
program=ra2
case ${1-} in
    --mission-test) program=ra2_bootstrap_test; shift ;;
    ra2|ra2-preview) program=$1; shift ;;
    -*|'') ;;
    *) echo "Usage: $0 [--low-cpu] [ra2|ra2-preview] [program arguments...]" >&2; exit 64 ;;
esac

if [ ! -x "$build/$program" ] || [ ! -f "$build/$program" ]; then
    echo "Cannot run $build/$program. Check RA2_BUILD_DIR." >&2
    exit 127
fi
lib=$deps/multilib/usr/lib32
if [ ! -x "$lib/ld-linux.so.2" ]; then
    echo "Missing i386 loader in $lib. Check RA2_LINUX_DEPS." >&2
    exit 127
fi

# Resolve relative directories before the game changes its cwd. DT_RPATH
# would otherwise win over --library-path if the old tree still existed.
lib=$(readlink -f -- "$lib")
binary=$(readlink -f -- "$build/$program")

# The optional desktop libraries also dlopen plugins. Keep these settings
# local to this process and leave explicit user choices intact.
if [ -f "$lib/mesa.json" ]; then
    if [ -z "${__EGL_VENDOR_LIBRARY_FILENAMES:-}${__EGL_VENDOR_LIBRARY_DIRS:-}" ]; then
        export __EGL_VENDOR_LIBRARY_FILENAMES="$lib/mesa.json"
    fi
    export LIBGL_DRIVERS_PATH="${LIBGL_DRIVERS_PATH:-$lib/dri}"
fi
if [ -d "$lib/pipewire-0.3" ]; then
    export PIPEWIRE_MODULE_DIR="${PIPEWIRE_MODULE_DIR:-$lib/pipewire-0.3}"
    export SPA_PLUGIN_DIR="${SPA_PLUGIN_DIR:-$lib/spa-0.2}"
fi
export RA2_ZIP_READER="$root/linux/native/zip_maps.py"
if [ "$program" = ra2_bootstrap_test ]; then
    exec python3 "$root/linux/native/mission_test.py" --interactive "$binary" --library-path "$lib" "$@"
fi
# Keep the same build, libraries and launcher if the menu starts a trial
# after --game-dir changed the working directory.
if [ "$program" = ra2 ]; then
    export RA2_TRIAL_RUNNER="$script"
    export RA2_BUILD_DIR="$(dirname -- "$binary")"
    export RA2_LINUX_DEPS="$(readlink -f -- "$deps")"
fi
exec "$lib/ld-linux.so.2" --inhibit-rpath '' --library-path "$lib" "$binary" "$@"
