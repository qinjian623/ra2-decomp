add_executable(ra2_tiles_test linux/map/tiles/tiles_test.cpp linux/map/tiles/tiles.cpp
    linux/simulation/units/encounter.cpp)
link_game(ra2_tiles_test)
add_test(NAME game_isometric_tiles COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/tiles_test.py" "$<TARGET_FILE:ra2_tiles_test>")
set_tests_properties(game_isometric_tiles PROPERTIES TIMEOUT 30 ENVIRONMENT
    "SDL_VIDEODRIVER=dummy;SDL_RENDER_DRIVER=software;SDL_AUDIODRIVER=dummy;RA2_CONFIG_READONLY=1")

add_executable(ra2_tile_control_test linux/map/tiles/control_test.cpp)
link_game(ra2_tile_control_test)
add_test(NAME game_terrain_reload COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/control_test.py" "$<TARGET_FILE:ra2_tile_control_test>")
set_tests_properties(game_terrain_reload PROPERTIES TIMEOUT 30 ENVIRONMENT
    "SDL_VIDEODRIVER=dummy;SDL_RENDER_DRIVER=software;SDL_AUDIODRIVER=dummy;RA2_CONFIG_READONLY=1")
