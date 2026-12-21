# SPDX-License-Identifier: GPL-3.0-or-later
set(production_sources
    "${CMAKE_CURRENT_LIST_DIR}/layout.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/production.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/skirmish.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../units/encounter.cpp")
add_executable(ra2_production_test
    "${CMAKE_CURRENT_LIST_DIR}/production_test.cpp"
    ${production_sources})
link_game(ra2_production_test)
add_test(NAME game_production_logic COMMAND ra2_production_test)
add_test(NAME game_production_save COMMAND ra2_production_test --save)
add_test(NAME game_production COMMAND ra2 --self-test --production)
add_test(NAME game_skirmish_logic COMMAND ra2_production_test --skirmish)
add_test(NAME game_skirmish COMMAND ra2 --self-test --skirmish)
set_tests_properties(game_production_logic game_production_save game_production
                     game_skirmish_logic game_skirmish PROPERTIES TIMEOUT 30
    ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_RENDER_DRIVER=software;SDL_AUDIODRIVER=dummy;RA2_CONFIG_READONLY=1")

add_executable(ra2_replay_test
    "${CMAKE_CURRENT_LIST_DIR}/replay_test.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/replay.cpp"
    ${production_sources})
link_game(ra2_replay_test)
add_test(NAME game_production_resume COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/replay_test.py" "$<TARGET_FILE:ra2_replay_test>")
set_tests_properties(game_production_resume PROPERTIES TIMEOUT 60)

add_executable(ra2_production_audio_test
    "${CMAKE_CURRENT_LIST_DIR}/feedback_test.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/feedback.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/replay.cpp"
    ${production_sources}
    "${CMAKE_CURRENT_LIST_DIR}/../../audio/library.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../../native/game_archive.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../../native/settings.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../../native/art_profile.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../../native/shortcuts.cpp")
link_game(ra2_production_audio_test)
add_test(NAME game_production_audio COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/feedback_test.py" "$<TARGET_FILE:ra2_production_audio_test>")
set_tests_properties(game_production_audio PROPERTIES TIMEOUT 60)

add_executable(ra2_production_map_test
    "${CMAKE_CURRENT_LIST_DIR}/map_test.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/replay.cpp"
    ${production_sources}
    "${CMAKE_CURRENT_LIST_DIR}/../../native/game_archive.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../../native/landscape.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../../map/overlay_pack.cpp")
link_game(ra2_production_map_test)
add_test(NAME game_production_maps COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/map_test.py" "$<TARGET_FILE:ra2_production_map_test>"
    "$<TARGET_FILE:ra2>")
set_tests_properties(game_production_maps PROPERTIES TIMEOUT 90)
unset(production_sources)
