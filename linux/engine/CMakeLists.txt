# The matching source assumes 32-bit pointers and 16-bit wchar_t.
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4 OR NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "Use i386 Clang for RA2_BUILD_ENGINE (see linux/README.md)")
endif()
find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)
set(RA2_TIBSUN "${PROJECT_SOURCE_DIR}/reference/tibsun/code" CACHE PATH "TibSun source headers")
find_path(RA2_WIN_HEADERS NAMES windows.h
    HINTS "${PROJECT_SOURCE_DIR}/toolchain/local/usr/include/wine/windows"
    PATH_SUFFIXES wine/windows wine/wine/windows)
if(NOT EXISTS "${RA2_WIN_HEADERS}/ddraw.h")
    message(FATAL_ERROR "Set RA2_WIN_HEADERS to the Wine windows header directory")
endif()
set(tree "${CMAKE_CURRENT_BINARY_DIR}/staged")
file(GLOB_RECURSE game_sources CONFIGURE_DEPENDS RELATIVE "${PROJECT_SOURCE_DIR}"
    "${PROJECT_SOURCE_DIR}/src/*.cpp")
file(GLOB_RECURSE game_headers CONFIGURE_DEPENDS
    "${PROJECT_SOURCE_DIR}/include/*" "${RA2_TIBSUN}/*.h" "${RA2_TIBSUN}/*.hh"
    "${RA2_TIBSUN}/*.hpp" "${RA2_TIBSUN}/*.inl" "${RA2_TIBSUN}/wolapi/wolapi_i.c"
    "${RA2_TIBSUN}/blowfish.cpp")
set(game_inputs ${game_sources})
list(TRANSFORM game_inputs PREPEND "${PROJECT_SOURCE_DIR}/")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/prepare.py" "${CMAKE_CURRENT_SOURCE_DIR}/clang.patch"
    ${game_headers} ${game_inputs})
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/prepare.py"
                "${tree}" --tibsun "${RA2_TIBSUN}" RESULT_VARIABLE status)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "Cannot prepare Linux sources")
endif()
list(TRANSFORM game_sources PREPEND "${tree}/")
set_property(SOURCE "${tree}/src/gscreen.cpp" "${tree}/src/winstub.cpp" "${tree}/src/movie.cpp"
    "${tree}/src/mainloop.cpp" "${tree}/src/wwmous.cpp" APPEND PROPERTY INCLUDE_DIRECTORIES
    "${CMAKE_CURRENT_SOURCE_DIR}/../ddraw")
set_property(SOURCE "${tree}/src/ion.cpp" APPEND PROPERTY INCLUDE_DIRECTORIES
    "${CMAKE_CURRENT_SOURCE_DIR}/../window")
foreach(source IN LISTS game_sources)
    if(source MATCHES "/vqalib/")
        set_property(SOURCE "${source}" APPEND PROPERTY COMPILE_OPTIONS "-iquote${tree}/include/vqalib")
    endif()
endforeach()

add_library(ra2_legacy_flags INTERFACE)
target_compile_features(ra2_legacy_flags INTERFACE cxx_std_17)
target_compile_options(ra2_legacy_flags INTERFACE
    -include crt.h -fshort-wchar -fno-builtin-wcslen -fdeclspec -fasm-blocks -fdelayed-template-parsing
    -fno-operator-names -fwrapv -fno-strict-aliasing -fno-delete-null-pointer-checks
    -fdata-sections -ffunction-sections -fno-pie -Wno-register -Wno-narrowing
    -Wno-microsoft -Wno-ignored-attributes -Wno-writable-strings -Wno-macro-redefined
    -Wno-address-of-temporary -Wno-invalid-source-encoding -Wno-switch
    -Wno-tautological-undefined-compare -Wno-dynamic-class-memaccess)
target_compile_definitions(ra2_legacy_flags INTERFACE NDEBUG WIN32 _WIN32_WINNT=0x0501
    NOMINMAX WIN32_LEAN_AND_MEAN WINE_UNICODE_NATIVE)
target_include_directories(ra2_legacy_flags INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/compat" "${CMAKE_CURRENT_SOURCE_DIR}/../compat"
    "${tree}/include" "${tree}/include/vqalib" "${CMAKE_CURRENT_SOURCE_DIR}/../wide")
target_include_directories(ra2_legacy_flags SYSTEM INTERFACE "${RA2_WIN_HEADERS}")
target_link_options(ra2_legacy_flags INTERFACE -no-pie -Wl,--gc-sections)
add_library(ra2_engine STATIC ${game_sources} components.cpp menu_backdrop.cpp screen_capture.cpp save_contents.cpp)
target_include_directories(ra2_engine PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../files")
target_include_directories(ra2_engine INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(ra2_engine PRIVATE ra2_legacy_flags)

add_library(ra2_instantiations OBJECT instantiations.cpp)
target_link_libraries(ra2_instantiations PRIVATE ra2_legacy_flags)
