# SPDX-License-Identifier: GPL-3.0-or-later
# The Mac executable runs the installed game directly. The standalone Linux
# tools and their generated training missions are separate entry points.
add_library(ra2_game_picker STATIC macos/native/choose_game.mm linux/native/steam_folders.cpp)
set_target_properties(ra2_game_picker PROPERTIES OBJCXX_STANDARD 17 OBJCXX_STANDARD_REQUIRED ON)
target_compile_features(ra2_game_picker PRIVATE cxx_std_17)
target_compile_options(ra2_game_picker PRIVATE "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
target_link_libraries(ra2_game_picker PRIVATE "-framework AppKit")
add_executable(ra2
    macos/native/main.cpp macos/native/playtest.cpp macos/native/find_game.cpp
    linux/native/installed_game.cpp linux/native/engine_session.cpp ${skirmish_sources}
    linux/native/settings.cpp linux/native/shortcuts.cpp linux/native/art_profile.cpp
    linux/native/game_archive.cpp linux/native/pcx_image.cpp
    linux/map/objects/scenery.cpp linux/map/objects/trial_images.cpp
    linux/map/objects/objects.cpp linux/map/tiles/tiles.cpp
    linux/map/voxel/model.cpp linux/map/voxel/vehicle.cpp
    linux/font/menu_text.cpp linux/font/trial_font.cpp)
target_include_directories(ra2 PRIVATE linux/native linux/simulation)
target_compile_definitions(ra2 PRIVATE RA2_ZIP_READER="zip_maps.py")
link_game(ra2)
target_link_libraries(ra2 PRIVATE ra2_codec ra2_metal ra2_game_picker)
include(linux/font/localization.cmake)

if(BUILD_TESTING)
    add_test(NAME arm64_steam_folders COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/steam_test.py" "$<TARGET_FILE:ra2>")
    set_tests_properties(arm64_steam_folders PROPERTIES TIMEOUT 45)
    if(Python3_VERSION VERSION_GREATER_EQUAL "3.10")
        add_test(NAME arm64_skirmish_sdk COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/ai/test_skirmish.py" --engine "$<TARGET_FILE:ra2>")
        add_test(NAME arm64_skirmish_policies COMMAND "${Python3_EXECUTABLE}" -B -m unittest
            linux.ai.test_mining linux.ai.test_operations linux.ai.test_support
            linux.ai.test_rendezvous linux.ai.test_volley)
        set_tests_properties(arm64_skirmish_policies PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
        set_tests_properties(arm64_skirmish_sdk arm64_skirmish_policies PROPERTIES TIMEOUT 60)
    endif()
    add_executable(arm64_save_test linux/storage/save_game_test.cpp linux/storage/check_save.cpp)
    link_game(arm64_save_test)
    target_link_libraries(arm64_save_test PRIVATE ra2_codec ra2_metal)
    add_test(NAME arm64_save_round_trip COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/linux/engine/arm64/save_roundtrip.py" "$<TARGET_FILE:arm64_save_test>")
    set_tests_properties(arm64_save_round_trip PROPERTIES TIMEOUT 60 ENVIRONMENT
        "RA2_CONFIG_READONLY=1;SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy;SDL_RENDER_DRIVER=software")
endif()

add_executable(ra2_metal_test EXCLUDE_FROM_ALL macos/native/metal_test.cpp linux/window/frame_upload.cpp)
target_compile_options(ra2_metal_test PRIVATE -ffp-contract=off)
target_compile_definitions(ra2_metal_test PRIVATE DIRECTDRAW_VERSION=0x0300)
target_include_directories(ra2_metal_test PRIVATE linux/window)
target_link_libraries(ra2_metal_test PRIVATE ra2_ddraw ra2_platform_flags ra2_metal SDL3::SDL3)

foreach(component terrain voxel lines radar cinematic preview interface backdrop)
    if(component STREQUAL "terrain")
        set(pixel_test "terrain/test/terrain_test.cpp")
    elseif(component STREQUAL "lines")
        set(pixel_test "lines/test/lines_test.cpp")
    else()
        set(pixel_test "${component}/tests/compare.cpp")
    endif()
    add_executable(ra2_${component}_test EXCLUDE_FROM_ALL "macos/native/gpu/${pixel_test}")
    link_game(ra2_${component}_test)
    target_link_libraries(ra2_${component}_test PRIVATE ra2_codec ra2_metal)
endforeach()
