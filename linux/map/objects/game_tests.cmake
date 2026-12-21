add_executable(ra2_objects_test linux/map/objects/objects_test.cpp linux/map/objects/objects.cpp
    linux/map/tiles/tiles.cpp linux/map/voxel/model.cpp
    linux/native/landscape.cpp linux/native/game_archive.cpp linux/map/overlay_pack.cpp)
link_game(ra2_objects_test)
add_test(NAME game_map_objects COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/objects_test.py" "$<TARGET_FILE:ra2_objects_test>" "$<TARGET_FILE:ra2>")
set_tests_properties(game_map_objects PROPERTIES TIMEOUT 30 ENVIRONMENT
    "SDL_VIDEODRIVER=dummy;SDL_RENDER_DRIVER=software;SDL_AUDIODRIVER=dummy;RA2_CONFIG_READONLY=1")
add_test(NAME game_trial_images COMMAND "${Python3_EXECUTABLE}"
    "${PROJECT_SOURCE_DIR}/linux/native/trial_images_test.py" "$<TARGET_FILE:ra2_bootstrap_test>")
set_tests_properties(game_trial_images PROPERTIES TIMEOUT 260)
add_test(NAME game_unit_art COMMAND "${Python3_EXECUTABLE}"
    "${PROJECT_SOURCE_DIR}/linux/native/unit_art_test.py" "$<TARGET_FILE:ra2>")
set_tests_properties(game_unit_art PROPERTIES TIMEOUT 300)
add_test(NAME game_unit_art_catalog COMMAND "${Python3_EXECUTABLE}"
    "${PROJECT_SOURCE_DIR}/linux/native/unit_art_catalog_test.py" "$<TARGET_FILE:ra2>")
add_test(NAME game_recommend_unit_art COMMAND "${Python3_EXECUTABLE}"
    "${PROJECT_SOURCE_DIR}/linux/native/recommend_unit_art_test.py" "$<TARGET_FILE:ra2>")
set_tests_properties(game_unit_art_catalog game_recommend_unit_art PROPERTIES TIMEOUT 120)
add_test(NAME game_sample_art COMMAND "${Python3_EXECUTABLE}"
    "${PROJECT_SOURCE_DIR}/linux/native/sample_art_test.py" "$<TARGET_FILE:ra2>")
set_tests_properties(game_sample_art PROPERTIES TIMEOUT 270)
