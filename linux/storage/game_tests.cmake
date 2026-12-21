# SPDX-License-Identifier: GPL-3.0-or-later
add_executable(ra2_save_game_test "${CMAKE_CURRENT_LIST_DIR}/save_game_test.cpp" "${CMAKE_CURRENT_LIST_DIR}/check_save.cpp")
link_game(ra2_save_game_test)
add_test(NAME game_save_game COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/save_roundtrip.py" "$<TARGET_FILE:ra2_save_game_test>" "$<TARGET_FILE:ra2>")
set_tests_properties(game_save_game PROPERTIES TIMEOUT 30
    ENVIRONMENT "RA2_CONFIG_READONLY=1;SDL_VIDEODRIVER=dummy;SDL_RENDER_DRIVER=software;SDL_AUDIODRIVER=dummy")
