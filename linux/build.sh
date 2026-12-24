#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Prepare local dependencies, build the Linux i386 binaries, then run CTest.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)"
build="$(realpath -m -- "${RA2_BUILD_DIR:-$root/build/game32}")"
deps=${RA2_LINUX_DEPS:-"$root/build/linux-deps"}
jobs=${CMAKE_BUILD_PARALLEL_LEVEL:-1}
profile=(--desktop)
options=()
limit=()
test_build=yes

usage() {
    echo "Usage: linux/build.sh [--jobs N] [--low-cpu] [--build-only] [--offline] [--cache DIR] [--desktop | --pipewire | --x11]"
    echo "  --jobs N      Run up to N compiler jobs. --low-cpu always uses one."
    echo "  --low-cpu     Limit the build and tests to one low-priority logical CPU."
    echo "  --build-only  Build the game and previewer without running CTest."
    echo "Override RA2_BUILD_DIR, RA2_LINUX_DEPS or CMAKE_BUILD_PARALLEL_LEVEL as needed."
}

while (( $# )); do
    case "$1" in
        --low-cpu) limit=(python3 "$root/linux/toolchain/low_cpu.py") ;;
        --jobs) [[ ${2:-} =~ ^[1-9][0-9]*$ ]] || { usage >&2; exit 64; }
                jobs=$2; shift ;;
        --build-only) test_build=no ;;
        --offline) export UV_OFFLINE=1; options+=(--offline) ;;
        --cache) [[ -n ${2:-} && $2 != --* ]] || { usage >&2; exit 64; }
                 options+=(--cache "$2"); shift ;;
        --desktop|--pipewire) profile=("$1") ;;
        --x11) profile=() ;;
        -h|--help) usage; exit 0 ;;
        *) usage >&2; exit 64 ;;
    esac
    shift
done

if (( ${#limit[@]} )); then jobs=1; fi
if [[ ! "$jobs" =~ ^[1-9][0-9]*$ ]]; then
    echo "CMAKE_BUILD_PARALLEL_LEVEL must be a positive integer." >&2
    exit 64
fi
sdk="$(realpath -m -- "$deps")"
if [[ "$build" == "$root" || "$build/" == "$sdk/"* ]]; then
    echo "Choose a separate RA2_BUILD_DIR outside the dependency directory." >&2
    exit 64
fi
if [[ -f "$build/CMakeCache.txt" ]] && {
    ! grep -Fxq "RA2_LINUX_DEPS:PATH=$sdk" "$build/CMakeCache.txt" ||
    ! grep -Fxq "RA2_SYSTEM_MULTILIB:BOOL=OFF" "$build/CMakeCache.txt"
}; then
    echo "This CMake cache uses different dependencies. Choose a new RA2_BUILD_DIR." >&2
    exit 1
fi

"${limit[@]}" python3 "$root/linux/toolchain/bootstrap.py" --output "$deps" "${profile[@]}" "${options[@]}"
"${limit[@]}" cmake -S "$root" -B "$build" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$root/linux/toolchain/i386.cmake" -DRA2_LINUX_DEPS:PATH="$sdk" \
    -DRA2_BUILD_ENGINE=ON -DBUILD_TESTING=ON
if [[ $test_build == no ]]; then
    "${limit[@]}" cmake --build "$build" --config Release --parallel "$jobs" --target ra2 ra2-preview
else
    "${limit[@]}" cmake --build "$build" --config Release --parallel "$jobs"
    (cd "$build" && "${limit[@]}" ctest -C Release --parallel 1 --output-on-failure)
fi
