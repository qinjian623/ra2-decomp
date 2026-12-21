# SPDX-License-Identifier: GPL-3.0-or-later
add_executable(ra2_font_test "${CMAKE_CURRENT_LIST_DIR}/font_test.cpp" "${CMAKE_CURRENT_LIST_DIR}/menu_text.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/menu_text_test.cpp")
link_game(ra2_font_test)
add_executable(ra2_owner_input_test "${CMAKE_CURRENT_LIST_DIR}/../window/owner_input_test.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../native/shortcuts.cpp")
target_include_directories(ra2_owner_input_test PRIVATE "${PROJECT_SOURCE_DIR}/src/resources")
link_game(ra2_owner_input_test)
add_test(NAME game_owner_input COMMAND ra2_owner_input_test)
set_tests_properties(game_owner_input PROPERTIES TIMEOUT 20 ENVIRONMENT
    "SDL_VIDEODRIVER=dummy;SDL_RENDER_DRIVER=software;SDL_AUDIODRIVER=dummy;RA2_CONFIG_READONLY=1;RA2_LANGUAGE=en")
if(TARGET ra2_localization)
    target_link_libraries(ra2_font_test PRIVATE ra2_localization)
    target_link_libraries(ra2_owner_input_test PRIVATE ra2_localization)
    add_test(NAME game_owner_input_zh COMMAND ra2_owner_input_test)
    set_tests_properties(game_owner_input_zh PROPERTIES TIMEOUT 20 ENVIRONMENT
        "SDL_VIDEODRIVER=dummy;SDL_RENDER_DRIVER=software;SDL_AUDIODRIVER=dummy;RA2_CONFIG_READONLY=1;RA2_LANGUAGE=zh")
endif()
add_test(NAME game_font COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/font_test.py" "$<TARGET_FILE:ra2_font_test>")
add_test(NAME game_menu_text COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/font_test.py" "$<TARGET_FILE:ra2_font_test>" --menu "$<TARGET_FILE:ra2>")
set_tests_properties(game_font PROPERTIES TIMEOUT 20 ENVIRONMENT "RA2_LANGUAGE=en")
set_tests_properties(game_menu_text PROPERTIES TIMEOUT 45 ENVIRONMENT "RA2_LANGUAGE=en")
add_executable(ra2_label_fallback_test "${CMAKE_CURRENT_LIST_DIR}/localization_test.cpp")
target_compile_features(ra2_label_fallback_test PRIVATE cxx_std_17)
add_test(NAME game_label_fallback COMMAND ra2_label_fallback_test en)
set_tests_properties(game_label_fallback PROPERTIES TIMEOUT 10 ENVIRONMENT "RA2_LANGUAGE=zh")
add_test(NAME game_font_license COMMAND ra2 --font-license)
if(TARGET ra2_localization)
    set_tests_properties(game_font_license PROPERTIES TIMEOUT 10 PASS_REGULAR_EXPRESSION "SIL OPEN FONT LICENSE")
    add_executable(ra2_label_test "${CMAKE_CURRENT_LIST_DIR}/localization_test.cpp")
    target_link_libraries(ra2_label_test PRIVATE ra2_localization)
    add_test(NAME game_labels_zh COMMAND ra2_label_test zh)
    add_test(NAME game_labels_en COMMAND ra2_label_test en)
    add_test(NAME game_menu_zh COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_LIST_DIR}/font_test.py" "$<TARGET_FILE:ra2_font_test>" --menu "$<TARGET_FILE:ra2>")
    set_tests_properties(game_menu_zh PROPERTIES TIMEOUT 45 ENVIRONMENT "RA2_LANGUAGE=zh")
    set_tests_properties(game_labels_zh PROPERTIES TIMEOUT 10
        ENVIRONMENT "RA2_LANGUAGE=;LC_ALL=;LC_MESSAGES=zh_CN.UTF-8;LANG=en_US.UTF-8")
    set_tests_properties(game_labels_en PROPERTIES TIMEOUT 10
        ENVIRONMENT "RA2_LANGUAGE=en;LC_ALL=zh_CN.UTF-8")
else()
    set_tests_properties(game_font_license PROPERTIES TIMEOUT 10 PASS_REGULAR_EXPRESSION "no embedded Chinese font")
endif()
if(RA2_FFMPEG)
    add_test(NAME game_movie_captions COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_LIST_DIR}/font_test.py" "$<TARGET_FILE:ra2_font_test>" --movie "$<TARGET_FILE:ra2>")
    set_tests_properties(game_movie_captions PROPERTIES TIMEOUT 20)
endif()
