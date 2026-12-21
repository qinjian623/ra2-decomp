add_library(ra2_codec STATIC ../../src/rle.cpp sprite_rle.cpp shp_frame.cpp)
target_include_directories(ra2_codec PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE compat)
target_compile_features(ra2_codec PUBLIC cxx_std_17)

if(BUILD_TESTING)
    add_executable(sprite_rle_test sprite_rle_test.cpp)
    target_link_libraries(sprite_rle_test PRIVATE ra2_codec)
    add_test(NAME sprite_rle COMMAND sprite_rle_test)
endif()
