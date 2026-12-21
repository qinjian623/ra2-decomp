# The playback test exercises the original audio initialization, resource
# loading and event loop, which require linking the full game.
add_executable(ra2_playback_test linux/audio/playback_test.cpp linux/audio/library.cpp
    linux/native/game_archive.cpp)
link_game(ra2_playback_test)
add_test(NAME game_audio_playback COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/playback_test.py" "$<TARGET_FILE:ra2_playback_test>")
add_test(NAME game_audio_library COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/playback_test.py" "$<TARGET_FILE:ra2_playback_test>" library)
set_tests_properties(game_audio_playback game_audio_library PROPERTIES TIMEOUT 30 ENVIRONMENT
    "SDL_AUDIODRIVER=dummy;SDL_VIDEODRIVER=dummy;RA2_CONFIG_READONLY=1")

add_executable(ra2_audio_dialog_test linux/audio/options_dialog_test.cpp
    linux/audio/options_dialog.cpp linux/audio/library.cpp linux/native/game_archive.cpp)
link_game(ra2_audio_dialog_test)
add_test(NAME game_audio_dialog COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/playback_test.py" "$<TARGET_FILE:ra2_audio_dialog_test>" dialog)
set_tests_properties(game_audio_dialog PROPERTIES TIMEOUT 30 ENVIRONMENT
    "SDL_AUDIODRIVER=dummy;SDL_VIDEODRIVER=dummy;SDL_RENDER_DRIVER=software;RA2_CONFIG_READONLY=1")
