# Exercise the original lobby and private game channels in separate processes.
add_executable(ra2_lan_test linux/net/lan_test.cpp)
link_game(ra2_lan_test)
add_test(NAME game_ipx_loopback COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/lan_test.py" "$<TARGET_FILE:ra2_lan_test>")
set_tests_properties(game_ipx_loopback PROPERTIES TIMEOUT 30)

add_executable(ra2_duel_test linux/net/duel_test.cpp linux/net/duel.cpp
    linux/simulation/units/encounter.cpp linux/native/landscape.cpp linux/native/game_archive.cpp
    linux/map/overlay_pack.cpp linux/map/tiles/tiles.cpp)
link_game(ra2_duel_test)
add_test(NAME game_lan_duel COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/lan_test.py" "$<TARGET_FILE:ra2_duel_test>" duel)
add_test(NAME game_lan_maps COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/duel_map_test.py" "$<TARGET_FILE:ra2_duel_test>")
set_tests_properties(game_lan_duel game_lan_maps PROPERTIES TIMEOUT 60)

add_executable(ra2_serial_test linux/net/serial_test.cpp)
link_game(ra2_serial_test)
add_test(NAME game_serial_pty COMMAND ra2_serial_test)
set_tests_properties(game_serial_pty PROPERTIES TIMEOUT 15)
