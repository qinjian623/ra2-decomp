add_library(ra2_logic STATIC ../../src/random.cpp)
target_include_directories(ra2_logic PRIVATE . PUBLIC ../../include)
# C++20 defines signed shifts. VC6 also wraps signed arithmetic and accepts
# unsigned constants in the signed Mix1/Mix2 tables.
target_compile_features(ra2_logic PRIVATE cxx_std_20)
target_compile_options(ra2_logic PRIVATE -fwrapv -Wno-narrowing)

if(BUILD_TESTING)
    add_executable(ra2_random_test random_test.cpp)
    target_link_libraries(ra2_random_test PRIVATE ra2_logic)
    add_test(NAME ra2_random COMMAND ra2_random_test)
endif()
