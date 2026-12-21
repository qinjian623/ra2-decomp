# SPDX-License-Identifier: GPL-3.0-or-later
add_executable(ra2_encounter_test
    "${CMAKE_CURRENT_LIST_DIR}/encounter_test.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/encounter.cpp")
link_game(ra2_encounter_test)
add_test(NAME game_encounter_logic COMMAND ra2_encounter_test)
add_test(NAME game_encounter COMMAND ra2 --self-test --encounter)
add_test(NAME game_encounter_save COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/roundtrip.py" "$<TARGET_FILE:ra2_encounter_test>")
set_tests_properties(game_encounter_logic game_encounter game_encounter_save PROPERTIES TIMEOUT 30
    ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_RENDER_DRIVER=software;SDL_AUDIODRIVER=dummy;RA2_CONFIG_READONLY=1")
