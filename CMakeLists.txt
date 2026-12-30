cmake_minimum_required(VERSION 3.16)
# Both game surfaces and the engine use MS-style property declarations.
if(NOT DEFINED CMAKE_CXX_COMPILER AND NOT DEFINED ENV{CXX} AND NOT CMAKE_TOOLCHAIN_FILE)
    find_program(ra2_clang NAMES clang++)
    if(ra2_clang)
        set(CMAKE_CXX_COMPILER "${ra2_clang}")
    endif()
endif()
project(ra2_linux LANGUAGES CXX)
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "RA2 needs Clang for __declspec(property). Configure with -DCMAKE_CXX_COMPILER=clang++")
endif()
include(CTest)
option(RA2_BUILD_ENGINE "Build the game engine for Linux i386 or Apple silicon" OFF)
if(RA2_BUILD_ENGINE AND NOT CMAKE_SYSTEM_NAME MATCHES "^(Linux|Darwin)$")
    message(FATAL_ERROR "Build the game on Linux i386 or Apple silicon, or set RA2_BUILD_ENGINE=OFF.")
endif()
find_package(SDL3 3.2 CONFIG REQUIRED)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR RA2_BUILD_ENGINE)
    add_subdirectory(linux/wide)
endif()
if(RA2_BUILD_ENGINE)
    if(APPLE)
        enable_language(OBJCXX)
        file(GLOB metal_sources CONFIGURE_DEPENDS "macos/native/gpu/*.mm" "macos/native/gpu/*/*.mm")
        add_library(ra2_metal STATIC macos/native/metal.mm ${metal_sources})
        set_target_properties(ra2_metal PROPERTIES OBJCXX_STANDARD 17 OBJCXX_STANDARD_REQUIRED ON)
        target_compile_options(ra2_metal PRIVATE -fobjc-arc -ffp-contract=off)
        target_include_directories(ra2_metal PUBLIC macos/native macos/native/gpu PRIVATE linux/window linux/ddraw)
        target_link_libraries(ra2_metal PRIVATE SDL3::SDL3 "-framework Metal"
            "-framework QuartzCore" "-framework AppKit")
    endif()
    add_subdirectory(linux/engine)
    add_subdirectory(linux/platform)
    add_subdirectory(linux/asm)
    add_subdirectory(linux/ddraw)
    add_subdirectory(linux/sync)
    add_subdirectory(linux/resources)
    add_subdirectory(linux/window)
    add_subdirectory(linux/audio)
    add_subdirectory(linux/net)
    add_subdirectory(linux/registry)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(STATUS "Building ra2-preview. Run linux/build.sh for the i386 ra2 engine.")
else()
    message(STATUS "Building the map and sprite preview only (ra2-preview).")
endif()
add_subdirectory(linux/codec)
add_subdirectory(linux/logic)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR RA2_BUILD_ENGINE)
    add_subdirectory(linux/files)
endif()
if(RA2_BUILD_ENGINE)
    add_subdirectory(linux/winfiles)
    add_subdirectory(linux/storage)
    add_subdirectory(linux/movie)
    if(RA2_LINUX_DEPS AND NOT RA2_SYSTEM_MULTILIB)
        set(audio_libdir "${RA2_LINUX_DEPS}/multilib/usr/lib32")
        file(GLOB pulse_helpers RELATIVE "${audio_libdir}" "${audio_libdir}/libpulsecommon-*.so")
        list(LENGTH pulse_helpers pulse_count)
        foreach(target ra2_audio ra2_movies)
            target_compile_definitions(${target} PRIVATE RA2_BUNDLED_AUDIO)
            target_link_libraries(${target} PRIVATE ${CMAKE_DL_LIBS})
            if(pulse_count EQUAL 1)
                target_compile_definitions(${target} PRIVATE RA2_PULSE_COMMON="${pulse_helpers}")
            endif()
        endforeach()
    endif()
endif()
add_subdirectory(linux/mix)
add_subdirectory(linux/map)
add_subdirectory(linux/surface)
add_library(ra2_video linux/assets.cpp linux/frame.cpp src/hicolor.cpp)
target_link_libraries(ra2_video PRIVATE ra2_codec ra2_logic ra2_mix ra2_map ra2_surface)
if(TARGET ra2_files)
    target_link_libraries(ra2_video PRIVATE ra2_files)
    target_compile_definitions(ra2_video PRIVATE RA2_PREVIEW_GAME_FILES)
endif()
target_compile_features(ra2_video PUBLIC cxx_std_17)
add_executable(ra2-preview linux/main.cpp)
target_link_libraries(ra2-preview PRIVATE ra2_video SDL3::SDL3)
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    # The official SDL3 framework can be placed alongside the standalone executable.
    set_property(TARGET ra2-preview APPEND PROPERTY BUILD_RPATH "@executable_path/Frameworks")
endif()
if(BUILD_TESTING OR RA2_BUILD_ENGINE)
    find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)
endif()
if(BUILD_TESTING)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test(NAME linux_low_cpu COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/toolchain/low_cpu_test.py")
        add_test(NAME linux_desktop_entry COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/toolchain/desktop_test.py")
        set_tests_properties(linux_desktop_entry PROPERTIES TIMEOUT 45 SKIP_RETURN_CODE 77)
    endif()
    add_test(NAME linux_preview_cli COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/linux/preview_test.py" "$<TARGET_FILE:ra2-preview>")
    set_tests_properties(linux_preview_cli PROPERTIES TIMEOUT 30)
    add_executable(frame_test linux/frame_test.cpp)
    target_link_libraries(frame_test PRIVATE ra2_video)
    add_test(NAME shp_frame COMMAND frame_test)
    add_test(NAME sdl_video COMMAND ra2-preview --test)
    set_tests_properties(sdl_video PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_RENDER_DRIVER=software" TIMEOUT 10)
endif()

if(RA2_BUILD_ENGINE)
    function(link_game target)
        target_sources(${target} PRIVATE
            $<TARGET_OBJECTS:ra2_instantiations> $<TARGET_OBJECTS:ra2_shroud>)
        if(APPLE)
            # ld64 searches archives repeatedly. Force the host's file
            # methods in before resolving the game's Win32 definitions.
            target_link_options(${target} PRIVATE
                "-Wl,-force_load,$<TARGET_FILE:ra2_files>" -Wl,-dead_strip)
            target_link_libraries(${target} PRIVATE ra2_legacy_flags ra2_files
                ra2_engine ra2_map ra2_mix ra2_asm ra2_ddraw ra2_audio ra2_movies
                ra2_net ra2_registry ra2_window ra2_resources ra2_winfiles ra2_sync
                ra2_storage ra2_system ra2_handles ra2_wide SDL3::SDL3)
            return()
        endif()
        # Load Linux file definitions before the matching Windows implementations.
        target_link_libraries(${target} PRIVATE ra2_legacy_flags
            -Wl,--whole-archive ra2_files -Wl,--no-whole-archive
            -Wl,--start-group ra2_engine ra2_map ra2_mix ra2_asm ra2_ddraw ra2_audio
            ra2_movies ra2_net ra2_registry ra2_window ra2_resources ra2_winfiles
            ra2_sync ra2_storage ra2_system ra2_handles ra2_wide -Wl,--end-group SDL3::SDL3)
        target_link_options(${target} PRIVATE -Wl,-z,noexecstack)
    endfunction()
    set(skirmish_sources
        linux/ai/skirmish/battle.cpp linux/ai/skirmish/setup.cpp linux/ai/skirmish/capture.cpp
        linux/ai/skirmish/peers.cpp
        linux/ai/skirmish/view.cpp linux/ai/skirmish/production.cpp linux/ai/skirmish/arsenal.cpp)
    if(APPLE)
        include(macos/native/engine.cmake)
        return()
    endif()
    add_executable(ra2 linux/font/trial_font.cpp linux/native/main.cpp linux/native/check.cpp linux/native/engine_session.cpp
        linux/native/installed_game.cpp
        ${skirmish_sources}
        linux/map/objects/scenery.cpp linux/map/objects/trial_images.cpp linux/map/voxel/vehicle.cpp
        linux/native/map_view.cpp linux/native/voxel_view.cpp linux/native/data_check.cpp linux/native/movie_view.cpp
        linux/native/image_view.cpp linux/native/pcx_image.cpp linux/native/interface_art.cpp
        linux/native/game_archive.cpp linux/native/catalog.cpp linux/native/unit_art_catalog.cpp linux/native/landscape.cpp linux/native/map_generator.cpp linux/storage/check_save.cpp
        linux/map/overlay_pack.cpp linux/native/menu.cpp linux/native/art_dialog.cpp linux/native/shortcuts.cpp linux/native/settings.cpp linux/native/art_profile.cpp linux/native/landscape_view.cpp
        linux/font/menu_text.cpp linux/map/tiles/tiles.cpp linux/map/voxel/model.cpp linux/map/objects/objects.cpp
        linux/net/duel.cpp linux/native/lan_names.cpp linux/native/network_dialog.cpp linux/native/lan_options.cpp linux/native/base_dialog.cpp
        linux/native/replay_dialog.cpp linux/native/file_picker.cpp linux/native/steam_folders.cpp
        linux/native/save_dialog.cpp linux/native/trial_ground.cpp
        linux/audio/library.cpp linux/audio/options_dialog.cpp linux/simulation/production/skirmish.cpp
        linux/simulation/units/encounter.cpp linux/simulation/units/encounter_view.cpp
        linux/simulation/production/production.cpp linux/simulation/production/production_view.cpp
        linux/simulation/production/replay.cpp linux/simulation/production/feedback.cpp
        linux/simulation/production/layout.cpp
        linux/native/terrain_view.cpp linux/simulation/terrain.cpp)
    target_include_directories(ra2 PRIVATE linux/simulation)
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/battle_fields.h"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/battle_fields.py"
            "${CMAKE_CURRENT_BINARY_DIR}/battle_fields.h"
        DEPENDS linux/native/battle_fields.py VERBATIM)
    target_sources(ra2 PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/battle_fields.h")
    set_source_files_properties(linux/native/game_archive.cpp PROPERTIES
        COMPILE_DEFINITIONS "RA2_ZIP_READER=\"${CMAKE_CURRENT_SOURCE_DIR}/linux/native/zip_maps.py\"")
    set_source_files_properties(linux/native/base_dialog.cpp PROPERTIES
        INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR};${CMAKE_CURRENT_SOURCE_DIR}/linux/native")
    link_game(ra2)
    target_link_libraries(ra2 PRIVATE ra2_codec)
    include(linux/font/localization.cmake)
    add_executable(ra2_bootstrap_test linux/font/trial_font.cpp linux/native/bootstrap_test.cpp linux/native/mission_test.cpp
        linux/ai/driver.cpp linux/ai/orders.cpp linux/ai/vision.cpp linux/ai/duel.cpp
        linux/native/engine_session.cpp linux/map/objects/scenery.cpp linux/map/objects/trial_images.cpp linux/map/voxel/vehicle.cpp
        linux/native/trial_record.cpp linux/native/trial_record_test.cpp linux/native/trial_campaign.cpp linux/native/trial_slots.cpp
        linux/native/record_test.cpp linux/native/mission_view.cpp linux/native/trial_results.cpp linux/native/trial_music.cpp linux/native/local_audio.cpp
        linux/native/local_effects.cpp linux/font/menu_text.cpp
        linux/native/skirmish_map.cpp linux/native/landscape.cpp linux/native/game_archive.cpp
        linux/native/trial_ground.cpp linux/map/tiles/tiles.cpp
        linux/map/overlay_pack.cpp
        linux/native/lan_mission_test.cpp linux/native/production_mission_test.cpp
        linux/native/factory_panel.cpp linux/native/trial_flight.cpp linux/native/trial_naval.cpp
        linux/native/trial_shields.cpp linux/native/trial_engineer.cpp linux/native/trial_sidebar.cpp
        linux/native/base_mission_test.cpp linux/native/base_controls_test.cpp linux/native/engine_skirmish.cpp
        linux/native/skirmish_random.cpp
        linux/native/base_lan_test.cpp)
    target_sources(ra2_bootstrap_test PRIVATE linux/native/settings.cpp linux/native/art_profile.cpp linux/native/shortcuts.cpp
        linux/native/minimap.cpp linux/native/lan_chat.cpp linux/native/lan_diplomacy.cpp linux/native/lan_speed.cpp linux/native/lan_save.cpp
        linux/native/lan_lobby.cpp linux/native/lan_names.cpp linux/native/lan_serial.cpp linux/native/lan_group.cpp)
    link_game(ra2_bootstrap_test)
    if(TARGET ra2_localization)
        target_link_libraries(ra2_bootstrap_test PRIVATE ra2_localization)
    endif()
    target_sources(ra2 PRIVATE linux/native/trial.cpp)
    target_compile_definitions(ra2 PRIVATE
        RA2_TRIAL_SCRIPT="${CMAKE_CURRENT_SOURCE_DIR}/linux/native/mission_test.py"
        RA2_TRIAL_BINARY="$<TARGET_FILE:ra2_bootstrap_test>")
    set(trial_music "${CMAKE_CURRENT_BINARY_DIR}/trial-score")
    add_custom_command(OUTPUT "${trial_music}/TRIAL01.WAV" "${trial_music}/TRIAL02.WAV"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/trial_score.py" "${trial_music}"
        DEPENDS linux/native/trial_score.py VERBATIM)
    add_custom_target(ra2_trial_music DEPENDS "${trial_music}/TRIAL01.WAV" "${trial_music}/TRIAL02.WAV")
    add_dependencies(ra2_bootstrap_test ra2_trial_music)
    add_dependencies(ra2 ra2_bootstrap_test)
    if(BUILD_TESTING)
        add_test(NAME game_version COMMAND ra2 --version)
        set_tests_properties(game_version PROPERTIES PASS_REGULAR_EXPRESSION "engine 1[.]001, product 1[.]11")
        include(linux/audio/game_tests.cmake)
        include(linux/storage/game_tests.cmake)
        include(linux/net/game_tests.cmake)
        add_test(NAME game_lan_windows COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/duel_view_test.py" "$<TARGET_FILE:ra2>")
        set_tests_properties(game_lan_windows PROPERTIES TIMEOUT 35)
        include(linux/font/game_tests.cmake)
        include(linux/map/tiles/game_tests.cmake)
        include(linux/map/voxel/game_tests.cmake)
        add_test(NAME game_voxel_view COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/voxel_view_test.py" "$<TARGET_FILE:ra2>")
        set_tests_properties(game_voxel_view PROPERTIES TIMEOUT 30)
        add_test(NAME game_image_view COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/image_view_test.py" "$<TARGET_FILE:ra2>")
        set_tests_properties(game_image_view PROPERTIES TIMEOUT 110)
        include(linux/map/objects/game_tests.cmake)
        include(linux/simulation/units/game_tests.cmake)
        include(linux/simulation/production/game_tests.cmake)
        add_executable(ra2_settings_test linux/native/settings_test.cpp
            linux/native/settings.cpp linux/native/art_profile.cpp linux/native/shortcuts.cpp)
        link_game(ra2_settings_test)
        add_test(NAME game_settings COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/settings_test.py" "$<TARGET_FILE:ra2_settings_test>")
        set_tests_properties(game_settings PROPERTIES TIMEOUT 30)
        add_executable(ra2_overlay_test linux/map/overlay_pack_test.cpp linux/map/overlay_pack.cpp)
        link_game(ra2_overlay_test)
        add_test(NAME game_overlay COMMAND ra2_overlay_test)
        add_executable(ra2_dialog_test linux/window/game_dialog_test.cpp)
        link_game(ra2_dialog_test)
        add_test(NAME game_dialogs COMMAND ra2_dialog_test)
        add_executable(ra2_vqa_test linux/movie/vqa_test.cpp)
        link_game(ra2_vqa_test)
        add_test(NAME game_vqa_movie COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/movie/vqa_test.py"
            "$<TARGET_FILE:ra2_vqa_test>" "$<TARGET_FILE:ra2>" "$<BOOL:${RA2_FFMPEG}>")
        set_tests_properties(game_vqa_movie PROPERTIES TIMEOUT 60)
        if(RA2_FFMPEG)
            add_executable(ra2_movie_test linux/movie/movie_test.cpp)
            link_game(ra2_movie_test)
            add_test(NAME game_bink_movie COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/linux/movie/movie_test.py"
                "$<TARGET_FILE:ra2_movie_test>" "$<TARGET_FILE:ra2>" "${RA2_FFMPEG}")
            set_tests_properties(game_bink_movie PROPERTIES TIMEOUT 30)
        endif()
        add_executable(ra2_wave_test linux/audio/wave_test.cpp)
        link_game(ra2_wave_test)
        add_test(NAME game_wave_format COMMAND ra2_wave_test)
        set_tests_properties(game_wave_format PROPERTIES TIMEOUT 10)
        add_executable(ra2_components_test linux/engine/components_test.cpp)
        link_game(ra2_components_test)
        add_test(NAME game_components COMMAND ra2_components_test)
        set_tests_properties(game_components PROPERTIES TIMEOUT 10 ENVIRONMENT "RA2_CONFIG_READONLY=1")
        add_executable(ra2_map_logic_test linux/simulation/map_test.cpp)
        link_game(ra2_map_logic_test)
        add_test(NAME game_map_logic COMMAND ra2_map_logic_test)
        add_executable(ra2_terrain_test linux/simulation/terrain_test.cpp linux/simulation/terrain.cpp)
        link_game(ra2_terrain_test)
        add_test(NAME game_terrain_logic COMMAND ra2_terrain_test)
        set_tests_properties(game_map_logic game_terrain_logic PROPERTIES TIMEOUT 20)
        add_test(NAME game_startup_data COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/startup_test.py" "$<TARGET_FILE:ra2>")
        add_test(NAME game_map_preview COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/map_view_test.py" "$<TARGET_FILE:ra2>")
        add_test(NAME game_zip_maps COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/zip_maps_test.py")
        add_test(NAME game_catalog COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/catalog_test.py" "$<TARGET_FILE:ra2>")
        add_test(NAME game_landscape COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/landscape_test.py" "$<TARGET_FILE:ra2>")
        set_tests_properties(game_startup_data game_map_preview game_landscape game_catalog PROPERTIES TIMEOUT 45)
        add_test(NAME game_interface_art COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/interface_art_test.py" "$<TARGET_FILE:ra2>")
        set_tests_properties(game_interface_art PROPERTIES TIMEOUT 190)
        add_test(NAME game_find_game COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/steam_test.py" "$<TARGET_FILE:ra2>")
        set_tests_properties(game_find_game PROPERTIES TIMEOUT 45)
        add_test(NAME game_resource_list COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/resource_list_test.py" "$<TARGET_FILE:ra2>")
        set_tests_properties(game_resource_list PROPERTIES TIMEOUT 90)
        add_test(NAME game_installed_campaign COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/installed_game_test.py" "$<TARGET_FILE:ra2>")
        set_tests_properties(game_installed_campaign PROPERTIES TIMEOUT 240)
        add_test(NAME game_installed_menu COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/installed_menu_test.py" "$<TARGET_FILE:ra2>")
        set_tests_properties(game_installed_menu PROPERTIES TIMEOUT 100 ENVIRONMENT
            "SDL_VIDEO_DRIVER=dummy;SDL_RENDER_DRIVER=software")
        add_test(NAME game_install COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/install_test.py" "$<TARGET_FILE:ra2>")
        set_tests_properties(game_install PROPERTIES TIMEOUT 90 ENVIRONMENT "RA2_CONFIG_READONLY=1")
        add_test(NAME game_bootstrap COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/bootstrap_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        set_tests_properties(game_bootstrap PROPERTIES TIMEOUT 45 ENVIRONMENT
            "SDL_VIDEO_DRIVER=dummy;SDL_RENDER_DRIVER=software;SDL_AUDIO_DRIVER=dummy;RA2_CONFIG_READONLY=1")
        target_sources(ra2_bootstrap_test PRIVATE linux/native/engine_menu_test.cpp)
        target_compile_definitions(ra2_bootstrap_test PRIVATE RA2_TEST_ENGINE_MENU RA2_TEST_SLOTS RA2_TEST_CHAT)
        add_test(NAME game_startup_media COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/media_test.py" "$<TARGET_FILE:ra2>" "$<TARGET_FILE:ra2_bootstrap_test>")
        set_tests_properties(game_startup_media PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77 ENVIRONMENT
            "SDL_VIDEO_DRIVER=dummy;SDL_RENDER_DRIVER=software;SDL_AUDIO_DRIVER=dummy;RA2_CONFIG_READONLY=1")
        add_test(NAME game_engine_menu COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/engine_menu_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        set_tests_properties(game_engine_menu PROPERTIES TIMEOUT 165 ENVIRONMENT
            "SDL_VIDEO_DRIVER=dummy;SDL_RENDER_DRIVER=software;SDL_AUDIO_DRIVER=dummy;RA2_CONFIG_READONLY=1")
        add_test(NAME game_engine_skirmish COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/engine_skirmish_test.py" "$<TARGET_FILE:ra2>")
        add_test(NAME game_engine_field COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/engine_field_test.py" "$<TARGET_FILE:ra2>")
        add_test(NAME game_engine_random COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/engine_random_test.py" "$<TARGET_FILE:ra2>")
        set_tests_properties(game_engine_skirmish game_engine_field game_engine_random PROPERTIES TIMEOUT 320)
        add_test(NAME game_trial_slots COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/trial_slots_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        add_test(NAME game_trial_save_list COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/trial_saves_test.py" "$<TARGET_FILE:ra2>")
        set_tests_properties(game_trial_slots game_trial_save_list PROPERTIES TIMEOUT 240)
        add_test(NAME game_network_saves COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/network_saves_test.py")
        set_tests_properties(game_network_saves PROPERTIES TIMEOUT 15)
        target_sources(ra2_bootstrap_test PRIVATE linux/native/lan_chat_test.cpp linux/native/lan_names_test.cpp)
        add_test(NAME game_lan_names COMMAND ra2_bootstrap_test --test-lan-names)
        target_compile_definitions(ra2_bootstrap_test PRIVATE RA2_TEST_MINIMAP)
        target_sources(ra2_bootstrap_test PRIVATE linux/native/minimap_test.cpp)
        add_test(NAME game_minimap COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/minimap_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        set_tests_properties(game_minimap PROPERTIES TIMEOUT 75)
        target_compile_definitions(ra2_bootstrap_test PRIVATE RA2_TEST_AUDIO)
        target_sources(ra2_bootstrap_test PRIVATE linux/native/trial_audio_test.cpp)
        add_test(NAME game_local_music COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/trial_score_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        set_tests_properties(game_local_music PROPERTIES TIMEOUT 105)
        add_test(NAME game_trial_audio COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/trial_audio_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        set_tests_properties(game_trial_audio PROPERTIES TIMEOUT 120)
        add_test(NAME game_mission COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/mission_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" "$<TARGET_FILE:ra2>")
        add_test(NAME game_record COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/record_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        add_test(NAME game_mission_controls COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/mission_test.py" --interactive
            "$<TARGET_FILE:ra2_bootstrap_test>" --self-test)
        add_test(NAME game_lan_mission COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_mission_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        add_test(NAME game_lan_lobby COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_lobby_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        set_tests_properties(game_lan_lobby PROPERTIES TIMEOUT 230)
        foreach(mode IN ITEMS options record save group strait)
            add_test(NAME game_lan_host_${mode} COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_rules_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" "${mode}")
            set_tests_properties(game_lan_host_${mode} PROPERTIES TIMEOUT 330)
        endforeach()
        add_test(NAME game_serial_match COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/serial_match_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        add_test(NAME game_serial_lobby COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/serial_match_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" lobby)
        add_test(NAME game_serial_menu COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/serial_match_test.py" "$<TARGET_FILE:ra2>" menu)
        set_tests_properties(game_serial_match game_serial_lobby game_serial_menu PROPERTIES TIMEOUT 280)
        add_test(NAME game_lan_controls COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_view_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        add_test(NAME game_base_lan COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_view_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" --base-battle --local-art)
        add_test(NAME game_base_lan_group COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_group_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        add_test(NAME game_lan_rejoin COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_group_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" --rejoin)
        add_test(NAME game_base_lan_mixed COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_group_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" --mixed)
        add_test(NAME game_base_lan_eight COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_group_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" --full)
        add_test(NAME game_base_lan_maps COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_group_map_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        add_test(NAME game_lan_shields COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_view_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" --base-battle --shields)
        add_test(NAME game_lan_air COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_view_test.py" "$<TARGET_FILE:ra2_bootstrap_test>"
            --base-battle --air-support --fog --local-art)
        add_test(NAME game_lan_fleet COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_view_test.py" "$<TARGET_FILE:ra2_bootstrap_test>"
            --base-battle --naval-support)
        add_test(NAME game_lan_strait COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_view_test.py" "$<TARGET_FILE:ra2_bootstrap_test>"
            --base-battle --strait)
        add_test(NAME game_serial_strait COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/serial_match_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" strait)
        set_tests_properties(game_lan_strait game_serial_strait PROPERTIES TIMEOUT 180)
        add_test(NAME game_lan_engineers COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_view_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" --base-battle --engineers --local-art)
        set_tests_properties(game_base_lan game_lan_shields game_lan_air game_lan_engineers game_lan_fleet PROPERTIES TIMEOUT 180)
        add_test(NAME game_lan_group_air COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_group_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" --air-support)
        add_test(NAME game_lan_teams COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_group_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" --teams)
        add_test(NAME game_lan_team_four COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_group_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" --team-four)
        set_tests_properties(game_lan_team_four game_base_lan_group game_lan_rejoin game_base_lan_mixed game_base_lan_eight game_base_lan_maps game_lan_group_air game_lan_teams PROPERTIES TIMEOUT 500)
        add_test(NAME game_skirmish_mission COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_mission_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" --skirmish)
        add_test(NAME game_skirmish_controls COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/mission_test.py" --interactive
            "$<TARGET_FILE:ra2_bootstrap_test>" --skirmish --self-test --language zh)
        add_test(NAME game_trial_record COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/trial_record_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        set_tests_properties(game_trial_record PROPERTIES TIMEOUT 360)
        add_test(NAME game_replay_camera COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/replay_camera_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        set_tests_properties(game_replay_camera PROPERTIES TIMEOUT 240)
        add_test(NAME game_lan_record COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_record_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        foreach(mode IN ITEMS defenses units sites river)
            add_test(NAME game_lan_record_${mode} COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_record_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" "${mode}")
        endforeach()
        set_tests_properties(game_lan_record game_lan_record_defenses game_lan_record_units game_lan_record_sites game_lan_record_river PROPERTIES TIMEOUT 520)
        add_test(NAME game_lan_save COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_save_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        set_tests_properties(game_lan_save PROPERTIES TIMEOUT 440)
        foreach(mode IN ITEMS group serial repeated exit defenses units ally list sites serial_sites serial_strait river serial_river)
            add_test(NAME game_lan_save_${mode} COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_save_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" "${mode}")
            set_tests_properties(game_lan_save_${mode} PROPERTIES TIMEOUT 300)
        endforeach()
        # The list test compares a full match and its continuation on an
        # external map with two AIs. Both halves use the normal network timer.
        set_tests_properties(game_lan_save_list PROPERTIES TIMEOUT 650)
        add_test(NAME game_trial_scenario COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/scenario_test.py" "$<TARGET_FILE:ra2>")
        add_test(NAME game_mission_triggers COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/mission_triggers_test.py" "$<TARGET_FILE:ra2>")
        add_test(NAME game_mission_objectives COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/mission_objectives_test.py" "$<TARGET_FILE:ra2>")
        add_test(NAME game_mission_scenes COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/mission_scene_test.py" "$<TARGET_FILE:ra2>")
        add_test(NAME game_mission_briefing COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/mission_briefing_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        set_tests_properties(game_mission_briefing PROPERTIES TIMEOUT 240)
        add_test(NAME game_mission_sites COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/mission_sites_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        set_tests_properties(game_mission_triggers game_mission_objectives game_mission_scenes
            game_mission_sites PROPERTIES TIMEOUT 180)
        add_test(NAME game_mission_escort COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/mission_escort_test.py" "$<TARGET_FILE:ra2>")
        add_test(NAME game_campaign_escort COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/mission_escort_test.py" "$<TARGET_FILE:ra2>" campaign)
        set_tests_properties(game_mission_escort game_campaign_escort PROPERTIES TIMEOUT 155)
        add_test(NAME game_mission_movies COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/mission_movies_test.py" "$<TARGET_FILE:ra2>" "$<BOOL:${RA2_FFMPEG}>")
        add_test(NAME game_mission_transmission COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/mission_movies_test.py" "$<TARGET_FILE:ra2>" "$<BOOL:${RA2_FFMPEG}>" --triggers)
        set_tests_properties(game_mission_movies game_mission_transmission PROPERTIES TIMEOUT 220)
        add_test(NAME game_mission_field COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/mission_field_test.py" "$<TARGET_FILE:ra2>")
        add_test(NAME game_mission_technology COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/mission_field_test.py" "$<TARGET_FILE:ra2>" --technology)
        add_test(NAME game_campaign_fields COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/mission_field_test.py" "$<TARGET_FILE:ra2>" --campaign-fields)
        set_tests_properties(game_trial_scenario game_mission_field game_mission_technology game_campaign_fields PROPERTIES TIMEOUT 220)
        add_test(NAME game_custom_campaign COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/campaign_files_test.py" "$<TARGET_FILE:ra2>")
        add_test(NAME game_campaign_record COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/campaign_files_test.py" "$<TARGET_FILE:ra2>" --record)
        add_test(NAME game_campaign_branches COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/campaign_files_test.py" "$<TARGET_FILE:ra2>" --branches)
        set_tests_properties(game_custom_campaign game_campaign_record game_campaign_branches PROPERTIES TIMEOUT 300)
        add_test(NAME game_screen_capture COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/screen_capture_test.py" "$<TARGET_FILE:ra2>")
        set_tests_properties(game_screen_capture PROPERTIES TIMEOUT 100)
        add_test(NAME game_display_change COMMAND ra2 --mission-test --self-test)
        set_tests_properties(game_display_change PROPERTIES TIMEOUT 80
            ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_RENDER_DRIVER=software;SDL_AUDIO_DRIVER=dummy;RA2_CONFIG_READONLY=1;RA2_TEST_DISPLAY=1"
            FAIL_REGULAR_EXPRESSION "Sanitizer;runtime error:")
        add_test(NAME game_paused_menu COMMAND ra2 --mission-test --scenario --language zh --self-test)
        set_tests_properties(game_paused_menu PROPERTIES TIMEOUT 90
            ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_RENDER_DRIVER=software;SDL_AUDIO_DRIVER=dummy;RA2_CONFIG_READONLY=1;RA2_TEST_PAUSED_MENU=1")
        add_test(NAME game_trial_campaign COMMAND ra2 --mission-test --campaign --language zh --self-test)
        set_tests_properties(game_trial_campaign PROPERTIES TIMEOUT 105
            ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_RENDER_DRIVER=software;SDL_AUDIO_DRIVER=dummy;RA2_CONFIG_READONLY=1")
        add_test(NAME game_trial_naval COMMAND ra2 --mission-test --naval --self-test --language zh)
        add_test(NAME game_trial_flight COMMAND ra2 --mission-test --flight --self-test --language zh)
        add_test(NAME game_sidebar_flight COMMAND ra2 --mission-test --flight --engine-sidebar --resolution 1280x720 --self-test --language zh)
        add_test(NAME game_sidebar_naval COMMAND ra2 --mission-test --naval --engine-sidebar --self-test)
        add_test(NAME game_trial_shields COMMAND ra2 --mission-test --production --shields --self-test --language zh)
        add_test(NAME game_trial_shield_ai COMMAND ra2 --mission-test --base-battle --shields --self-test)
        set_tests_properties(game_trial_shield_ai PROPERTIES TIMEOUT 120
            ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_RENDER_DRIVER=software;SDL_AUDIO_DRIVER=dummy;RA2_CONFIG_READONLY=1;RA2_TEST_SHIELD_AI=1")
        add_test(NAME game_trial_defense COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/trial_defense_test.py" "$<TARGET_FILE:ra2>")
        set_tests_properties(game_trial_defense PROPERTIES TIMEOUT 200)
        add_test(NAME game_trial_sidebar COMMAND ra2 --mission-test --production --engine-sidebar --self-test --language zh)
        add_test(NAME game_sidebar_combined COMMAND ra2 --mission-test --production --engine-sidebar --engineers --shields --self-test --language zh)
        add_test(NAME game_sidebar_shields COMMAND ra2 --mission-test --production --engine-sidebar --shields --self-test)
        add_test(NAME game_trial_engineers COMMAND ra2 --mission-test --production --engineers --self-test --language zh)
        add_test(NAME game_factory_shields COMMAND ra2 --mission-test --production --shields --engineers --self-test)
        add_test(NAME game_wide_flight COMMAND ra2 --mission-test --flight --resolution 1600x900 --self-test)
        add_test(NAME game_wide_shields COMMAND ra2 --mission-test --production --shields --resolution 1280x720 --self-test)
        add_test(NAME game_wide_campaign COMMAND ra2 --mission-test --sample-campaign --resolution 1920x1080 --self-test)
        set_tests_properties(game_wide_flight game_wide_shields game_wide_campaign
            game_trial_flight game_trial_naval game_trial_shields game_trial_engineers game_trial_sidebar
            game_sidebar_combined game_sidebar_shields game_sidebar_flight game_sidebar_naval
            game_factory_shields PROPERTIES TIMEOUT 120
            ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_RENDER_DRIVER=software;SDL_AUDIO_DRIVER=dummy;RA2_CONFIG_READONLY=1")
        add_test(NAME game_base_air COMMAND ra2 --mission-test --base-battle --air-support --self-test)
        add_test(NAME game_base_air_units COMMAND ra2 --mission-test --base-battle --air-support
            --engineers --starting-units 5 --self-test --language zh)
        add_test(NAME game_base_air_guards COMMAND ra2 --mission-test --base-battle --air-support
            --starting-units 10 --fog --engineers --defenses --engine-sidebar --shields --self-test)
        add_test(NAME game_base_air_raid COMMAND ra2 --mission-test --base-battle --air-support
            --starting-units 4 --players 3 --self-test)
        add_test(NAME game_base_air_fog COMMAND ra2 --mission-test --base-battle --air-support --side blue
            --fog --language zh --self-test)
        add_test(NAME game_base_sidebar COMMAND ra2 --mission-test --base-battle --engine-sidebar --shields --self-test)
        add_test(NAME game_air_sidebar COMMAND ra2 --mission-test --base-battle --engine-sidebar --air-support
            --side blue --fog --shields --self-test --language zh)
        set_tests_properties(game_base_air game_base_air_units game_base_air_guards game_base_air_raid
            game_base_air_fog game_base_sidebar game_air_sidebar PROPERTIES TIMEOUT 180
            ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_RENDER_DRIVER=software;SDL_AUDIO_DRIVER=dummy;RA2_CONFIG_READONLY=1")
        set_property(TEST game_base_air_fog APPEND PROPERTY ENVIRONMENT "RA2_TEST_AIR_AUDIO=1")
        add_test(NAME game_factory_controls COMMAND ra2 --mission-test --production --self-test --language zh)
        add_test(NAME game_base_controls COMMAND ra2 --language zh --mission-test --base-battle --self-test)
        add_test(NAME game_base_units COMMAND ra2 --mission-test --base-battle --starting-units 6 --fog
                 --side blue --credits 15000 --self-test)
        add_test(NAME game_base_guards COMMAND ra2 --mission-test --base-battle --starting-units 10 --fog
                 --engineers --shields --defenses --engine-sidebar --crates --self-test)
        add_test(NAME game_base_defense COMMAND ra2 --mission-test --base-battle --defenses --fog
                 --engine-sidebar --shields --engineers --self-test)
        add_test(NAME game_base_destroy_all COMMAND ra2 --mission-test --base-battle --destroy-all --self-test)
        add_test(NAME game_base_destroy_eight COMMAND ra2 --mission-test --base-battle --players 8 --destroy-all --self-test)
        add_test(NAME game_base_crates COMMAND ra2 --mission-test --base-battle --crates
                 --naval-support --air-support --shields --engineers --engine-sidebar --self-test)
        add_test(NAME game_base_fog COMMAND ra2 --mission-test --base-battle --fog --side blue --credits 5000 --difficulty hard --self-test)
        add_test(NAME game_base_shroud COMMAND ra2 --mission-test --base-battle --shroud --credits 20000 --difficulty easy --self-test)
        add_test(NAME game_base_ally COMMAND ra2 --mission-test --base-battle --players 3 --teams 1 1 0 --engine-sidebar --self-test)
        add_test(NAME game_base_teams COMMAND ra2 --mission-test --base-battle --players 4 --teams 1 2 1 2 --engineers
            --air-support --engine-sidebar --shields --self-test)
        add_test(NAME game_base_navy COMMAND ra2 --mission-test --base-battle --naval-support --self-test)
        add_test(NAME game_base_strait COMMAND ra2 --mission-test --base-battle --strait --self-test)
        add_test(NAME game_base_strait_air COMMAND ra2 --mission-test --base-battle --strait --air-support --self-test)
        add_test(NAME game_base_strait_combined COMMAND ra2 --mission-test --base-battle --strait
            --air-support --engineers --defenses --engine-sidebar --self-test)
        add_test(NAME game_base_fleet COMMAND ra2 --mission-test --base-battle --naval-support --air-support
            --shields --engineers --engine-sidebar --players 4 --teams 1 2 1 2 --self-test)
        add_test(NAME game_base_three COMMAND ra2 --mission-test --base-battle --players 3 --engine-sidebar --fog --self-test)
        add_test(NAME game_base_four COMMAND ra2 --mission-test --base-battle --players 4 --side blue --self-test)
        add_test(NAME game_base_eight COMMAND ra2 --mission-test --base-battle --players 8 --engine-sidebar
            --teams 1 2 1 2 1 2 1 2 --self-test)
        add_test(NAME game_base_large_navy COMMAND ra2 --mission-test --base-battle --players 8 --engine-sidebar
            --teams 1 2 1 2 1 2 1 2 --naval-support --air-support --engineers --shields --defenses --self-test)
        add_test(NAME game_base_group_air COMMAND ra2 --mission-test --base-battle --players 4 --air-support --fog
            --engine-sidebar --self-test)
        add_test(NAME game_base_fog_lan COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/lan_view_test.py" "$<TARGET_FILE:ra2_bootstrap_test>"
            --base-battle --fog --credits 15000)
        set_tests_properties(game_base_fog_lan PROPERTIES TIMEOUT 180)
        set_tests_properties(game_base_units game_base_guards game_base_defense game_base_fog game_base_shroud game_base_three game_base_four game_base_group_air
            game_base_ally game_base_teams game_base_navy game_base_strait game_base_strait_air game_base_strait_combined game_base_fleet game_base_eight game_base_large_navy PROPERTIES TIMEOUT 180
            ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_RENDER_DRIVER=software;SDL_AUDIO_DRIVER=dummy;RA2_CONFIG_READONLY=1")
        set_property(TEST game_base_navy APPEND PROPERTY ENVIRONMENT "RA2_TEST_FLEET_AI=1")
        add_test(NAME game_base_mission COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/base_mission_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        add_test(NAME game_ai COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/ai/test_arena.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        set_tests_properties(game_ai PROPERTIES TIMEOUT 180)
        target_sources(ra2_bootstrap_test PRIVATE linux/ai/skirmish/frame_test.cpp
            linux/ai/skirmish/peers.cpp linux/ai/skirmish/view.cpp)
        target_compile_definitions(ra2_bootstrap_test PRIVATE RA2_TEST_SKIRMISH_FRAME)
        add_test(NAME game_skirmish_bot COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/ai/test_skirmish.py" --engine "$<TARGET_FILE:ra2>"
            --bootstrap "$<TARGET_FILE:ra2_bootstrap_test>")
        add_test(NAME game_skirmish_mining COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/ai/test_mining.py")
        add_test(NAME game_skirmish_support COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/ai/test_support.py")
        add_test(NAME game_skirmish_operations COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/ai/test_operations.py")
        add_test(NAME game_skirmish_rendezvous COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/ai/test_rendezvous.py")
        add_test(NAME game_skirmish_volley COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/ai/test_volley.py")
        set_tests_properties(game_skirmish_bot game_skirmish_mining game_skirmish_support
            game_skirmish_operations game_skirmish_rendezvous game_skirmish_volley PROPERTIES TIMEOUT 30)
        add_test(NAME game_factory_mission COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/production_mission_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        add_test(NAME game_scout_maps COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/scout_map_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        add_test(NAME game_random_map COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/random_map_test.py" "$<TARGET_FILE:ra2>")
        add_test(NAME game_random_islands COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/random_map_test.py" "$<TARGET_FILE:ra2>" --islands)
        add_test(NAME game_map_seed COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/map_seed_test.py" "$<TARGET_FILE:ra2>")
        set_tests_properties(game_random_map game_random_islands game_map_seed PROPERTIES TIMEOUT 240)
        add_test(NAME game_base_maps COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/base_map_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        add_test(NAME game_base_channel COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/channel_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        add_test(NAME game_lan_channel COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/channel_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" --lan)
        add_test(NAME game_channel_restore COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/channel_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" --restore)
        set_tests_properties(game_base_channel game_lan_channel game_channel_restore PROPERTIES TIMEOUT 240)
        add_test(NAME game_lan_island_fleet COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/channel_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" --islands --lan)
        add_test(NAME game_island_restore COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/channel_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" --islands --restore)
        set_tests_properties(game_lan_island_fleet game_island_restore PROPERTIES TIMEOUT 300)
        add_test(NAME game_trial_terrain COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/trial_terrain_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        add_test(NAME game_trial_bridges COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/trial_bridge_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        set_tests_properties(game_trial_terrain game_trial_bridges PROPERTIES TIMEOUT 300)
        add_test(NAME game_trial_high_bridges COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/trial_high_bridge_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        set_tests_properties(game_trial_high_bridges PROPERTIES TIMEOUT 420)
        add_test(NAME game_bridge_huts COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/trial_bridge_hut_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        add_test(NAME game_bridge_piers COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/trial_bridge_hut_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" --piers)
        set_tests_properties(game_bridge_huts game_bridge_piers PROPERTIES TIMEOUT 300)
        add_test(NAME game_trial_civilians COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/trial_civilian_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        add_test(NAME game_trial_sites COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/trial_sites_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        set_tests_properties(game_trial_civilians game_trial_sites PROPERTIES TIMEOUT 300)
        add_test(NAME game_base_lan_map COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/base_map_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" --lan)
        add_test(NAME game_lan_island_air COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/base_map_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" --lan-air)
        set_tests_properties(game_base_lan_map game_lan_island_air PROPERTIES TIMEOUT 245)
        # These tests intentionally exercise the shared adapter allocator.
        # Don't take all eight addresses from concurrent desktop sessions.
        set_tests_properties(game_lan_duel game_lan_maps game_lan_mission game_ipx_loopback
            PROPERTIES RESOURCE_LOCK ra2_ipx_auto)
        add_test(NAME game_trial_store COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/trial_store_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
        add_test(NAME game_motion_store COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/trial_store_test.py" "$<TARGET_FILE:ra2_bootstrap_test>" --motion)
        set_tests_properties(game_motion_store PROPERTIES TIMEOUT 90)
        set_tests_properties(game_scout_maps game_base_maps game_trial_store PROPERTIES TIMEOUT 240)
        set_tests_properties(game_lan_mission game_lan_controls game_skirmish_mission game_factory_mission game_base_mission PROPERTIES TIMEOUT 180)
        set_tests_properties(game_mission game_mission_controls game_skirmish_controls game_factory_controls game_base_controls game_base_destroy_all game_base_destroy_eight game_base_crates game_record PROPERTIES TIMEOUT 180 ENVIRONMENT
            "SDL_VIDEO_DRIVER=dummy;SDL_RENDER_DRIVER=software;SDL_AUDIO_DRIVER=dummy;RA2_CONFIG_READONLY=1")
        set_property(SOURCE linux/native/menu.cpp APPEND PROPERTY COMPILE_DEFINITIONS RA2_TEST_LAN_MENU)
        add_test(NAME game_lan_strait_menu COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/network_menu_test.py" "$<TARGET_FILE:ra2>" --strait)
        add_test(NAME game_lan_river_menu COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/network_menu_test.py" "$<TARGET_FILE:ra2>" --river)
        set_tests_properties(game_lan_strait_menu game_lan_river_menu PROPERTIES TIMEOUT 290)
        add_test(NAME game_lan_menu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/network_menu_test.py" "$<TARGET_FILE:ra2>")
        add_test(NAME game_lan_group_menu COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/native/network_menu_test.py" "$<TARGET_FILE:ra2>" --group)
        set_tests_properties(game_lan_menu PROPERTIES TIMEOUT 290)
        set_tests_properties(game_lan_group_menu PROPERTIES TIMEOUT 570)
        add_test(NAME game_menu COMMAND ra2 --self-test --menu)
        add_test(NAME game_engine COMMAND ra2 --self-test)
        add_test(NAME game_terrain COMMAND ra2 --self-test --terrain)
        add_test(NAME game_movie_volume COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/linux/movie/volume_test.py"
            "$<TARGET_FILE:ra2_vqa_test>" "$<TARGET_FILE:ra2>" "$<BOOL:${RA2_FFMPEG}>")
        set_tests_properties(game_movie_volume PROPERTIES TIMEOUT 90 SKIP_RETURN_CODE 77)
        add_executable(ra2_art_test linux/engine/art_test.cpp)
        link_game(ra2_art_test)
        add_test(NAME game_art_ownership COMMAND ra2_art_test)
        add_executable(ra2_mix_cache_test linux/engine/mix_cache_test.cpp)
        link_game(ra2_mix_cache_test)
        add_test(NAME game_mix_cache COMMAND ra2_mix_cache_test)
        set_tests_properties(game_engine game_terrain game_dialogs game_menu game_art_ownership game_mix_cache PROPERTIES TIMEOUT 15 ENVIRONMENT
            "SDL_VIDEO_DRIVER=dummy;SDL_RENDER_DRIVER=software;SDL_AUDIO_DRIVER=dummy;RA2_CONFIG_READONLY=1")
    endif()
endif()
