# Only the game ABI uses 16-bit wchar_t. Do not propagate this compiler option
# to SDL, the native tools or other targets linking the static library.
add_library(ra2_wide STATIC strings.cpp transcode.cpp format.cpp)
target_include_directories(ra2_wide PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(ra2_wide PRIVATE cxx_std_17)
# Clang can replace UTF-16 length loops with the host's UTF-32 wcslen at -O2.
target_compile_options(ra2_wide PRIVATE -fshort-wchar -fno-builtin-wcslen)
target_compile_definitions(ra2_wide PRIVATE RA2_WIDE_IMPLEMENTATION)

if(BUILD_TESTING)
    add_executable(wide_test wide_test.cpp)
    target_compile_features(wide_test PRIVATE cxx_std_17)
    target_compile_options(wide_test PRIVATE -fshort-wchar -fno-builtin-wcslen)
    target_link_libraries(wide_test PRIVATE ra2_wide)
    add_test(NAME utf16_strings COMMAND wide_test)
endif()
