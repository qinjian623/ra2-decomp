add_executable(ra2_voxel_test linux/map/voxel/model_test.cpp linux/map/voxel/model.cpp)
link_game(ra2_voxel_test)
add_test(NAME game_voxel_model COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/model_test.py" "$<TARGET_FILE:ra2_voxel_test>")
set_tests_properties(game_voxel_model PROPERTIES TIMEOUT 30 ENVIRONMENT
    "SDL_VIDEODRIVER=dummy;SDL_RENDER_DRIVER=software;SDL_AUDIODRIVER=dummy;RA2_CONFIG_READONLY=1")
add_test(NAME game_vehicle_models COMMAND "${Python3_EXECUTABLE}"
    "${PROJECT_SOURCE_DIR}/linux/native/vehicle_test.py" "$<TARGET_FILE:ra2>")
set_tests_properties(game_vehicle_models PROPERTIES TIMEOUT 180)
