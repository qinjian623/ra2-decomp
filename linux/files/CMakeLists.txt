# Keep the public game class declarations, without leaking a replacement
# windows.h or io.h into SDL or other targets. The game uses a pointer-sized
# opaque handle, including on i386.
set(file_headers "${CMAKE_CURRENT_BINARY_DIR}/include/ra2_files")
foreach(name wwfile rawfile bfiofile)
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/../../include/${name}.h")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
    file(READ "${source}" header)
    string(REPLACE "#include <io.h>" "" header "${header}")
    string(REPLACE "#include <windows.h>" "" header "${header}")
    string(REPLACE "#define HANDLE_TYPE HANDLE" "#define HANDLE_TYPE void *" header "${header}")
    string(REPLACE "INVALID_HANDLE_VALUE" "reinterpret_cast<void *>(-1)" header "${header}")
    file(GENERATE OUTPUT "${file_headers}/${name}.h" CONTENT "${header}")
endforeach()

add_library(ra2_files STATIC files.cpp path.cpp optical.cpp installed_release.cpp)
target_include_directories(ra2_files PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(ra2_files SYSTEM PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/include")
target_compile_features(ra2_files PUBLIC cxx_std_17)
# A 32-bit build may open small files on a filesystem with 64-bit inode numbers.
target_compile_definitions(ra2_files PRIVATE _FILE_OFFSET_BITS=64 _TIME_BITS=64)

if(TARGET ra2_handles)
    target_link_libraries(ra2_files PRIVATE ra2_handles)
    target_compile_definitions(ra2_files PRIVATE RA2_PLATFORM_HANDLES)
endif()

if(BUILD_TESTING)
    add_executable(files_test files_test.cpp)
    target_link_libraries(files_test PRIVATE ra2_files)
    add_test(NAME native_files COMMAND files_test)
    set_tests_properties(native_files PROPERTIES TIMEOUT 10)
endif()
