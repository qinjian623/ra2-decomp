#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Build for Apple silicon. Verify the finished ZIP with verify.sh.
set -euo pipefail
if [[ $# -lt 2 || $# -gt 3 || -z "$1" || -z "$2" ]]; then
    echo "Usage: $0 DEPS NEW_OUTPUT [STEAM_GAME_DIR]" >&2
    exit 64
fi
if [[ $(uname -s) != Darwin ]]; then
    echo "Build the native Apple silicon app on macOS." >&2
    exit 1
fi
here=$(cd "$(dirname "$0")" && pwd -P)
root=$(cd "$here/../.." && pwd -P)
deps=$(cd "$1" && pwd -P)
out=$2
shift 2
if [[ -e "$out" || -L "$out" ]]; then
    echo "Output already exists: $out" >&2
    exit 1
fi
for item in windows/windows.h tibsun/code/always.h gamemd.res sdl3/lib/libSDL3.a \
            sdl3/lib/cmake/SDL3/SDL3Config.cmake ffmpeg/bin/ffmpeg; do
    if [[ ! -s "$deps/$item" ]]; then
        echo "Missing $deps/$item. Prepare dependencies with macos/native/dependencies.sh." >&2
        exit 1
    fi
done
if [[ $# == 1 ]]; then
    python3 -B "$here/../local_game.py" "$1"
fi

parent=$(dirname "$out")
mkdir -p "$parent"
work=$(mktemp -d "$parent/.ra2-native-build.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
build="$work/build"
cmake -G Ninja -S "$root" -B "$build" -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 \
    -DSDL3_DIR="$deps/sdl3/lib/cmake/SDL3" -DRA2_TIBSUN="$deps/tibsun/code" \
    -DRA2_WIN_HEADERS="$deps/windows" -DRA2_COMPILED_RESOURCES="$deps/gamemd.res" \
    -DRA2_FFMPEG:STRING=ffmpeg -DRA2_BUILD_ENGINE=ON -DBUILD_TESTING=ON

# The repository also contains Linux-only targets. Select the native tests
# explicitly so a missing port cannot silently disappear from a full build.
gpu_tests=(ra2_metal_test ra2_terrain_test ra2_voxel_test ra2_lines_test ra2_radar_test
           ra2_cinematic_test ra2_preview_test ra2_interface_test ra2_backdrop_test arm64_wave_test arm64_sprite_test)
targets=(ra2 "${gpu_tests[@]}" ra2_fastmath_test arm64_lcw_test arm64_lzo_test arm64_digest_test
         arm64_swizzle_test arm64_save_test arm64_vqa_test ra2_asm_test wide_test handles_test
         dsound_test audio_driver_test platform_test sync_test sync_ipc_test files_test net_test winfiles_test
         registry_test storage_test resources_test ddraw_test sprite_rle_test
         ra2_random_test mix_test map_preview_test ra2_surface_test)
cmake --build "$build" --parallel 4 --target "${targets[@]}"
if [[ $(uname -m) != arm64 ]]; then
    # We still compile all tests. Only an arm64 host can execute the build.
    echo "Cross-compiled for arm64. Run the engine and Metal tests on Apple silicon."
    bash "$here/package.sh" "$deps" "$build/ra2" "$out" "$@"
    exit 0
fi
tests='arm64_.*|engine_assembly|engine_projectile_angles|utf16_strings|linux_handles|linux_system|linux_sync|linux_sync_ipc'
tests+='|native_dsound|native_dsound_no_device|game_audio_driver'
tests+='|native_files|linux_udp_loopback|win32_file_calls|linux_registry|native_storage|linux_resources'
tests+='|native_ddraw|sprite_rle|ra2_random|mix_archive|map_preview|native_surface'
ctest --test-dir "$build" --output-on-failure --no-tests=error -R "^($tests)$"
# Some virtualized CI runners have no Metal device. A failure when a device
# is present must fail the build.
device=$(swift -e 'import Metal; print(MTLCreateSystemDefaultDevice() == nil ? "none" : "metal")')
if [[ "$device" == metal ]]; then
    for test in "${gpu_tests[@]}"; do "$build/$test"; done
else
    echo "Metal readback test skipped: no Metal device on this runner."
fi
bash "$here/package.sh" "$deps" "$build/ra2" "$out" "$@"
