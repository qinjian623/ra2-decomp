# The original game uses Win32 data layouts. Apple Silicon uses a separate
# staged port with native pointers and the same 16-bit character encoding.
set(stage_options)
set(stage_dependencies)
if(APPLE)
    if(NOT (CMAKE_SIZEOF_VOID_P EQUAL 8 AND CMAKE_CXX_COMPILER_ID MATCHES "Clang"
            AND (CMAKE_OSX_ARCHITECTURES STREQUAL "arm64" OR
                 (NOT CMAKE_OSX_ARCHITECTURES AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64)$"))))
        message(FATAL_ERROR "The macOS engine requires Apple Silicon and Clang")
    endif()
    list(APPEND stage_options --apple-arm64)
    file(GLOB gpu_transforms CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/arm64/*_gpu.py")
    list(APPEND stage_dependencies ${gpu_transforms} "${CMAKE_CURRENT_SOURCE_DIR}/prepare_arm64.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/arm64.patch")
elseif(NOT CMAKE_SIZEOF_VOID_P EQUAL 4 OR NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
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
    "${PROJECT_SOURCE_DIR}/src/*.h"
    "${PROJECT_SOURCE_DIR}/include/*" "${RA2_TIBSUN}/*.h" "${RA2_TIBSUN}/*.hh"
    "${RA2_TIBSUN}/*.hpp" "${RA2_TIBSUN}/*.inl" "${RA2_TIBSUN}/wolapi/wolapi_i.c"
    "${RA2_TIBSUN}/blowfish.cpp")
set(game_inputs ${game_sources})
list(TRANSFORM game_inputs PREPEND "${PROJECT_SOURCE_DIR}/")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/prepare.py" "${CMAKE_CURRENT_SOURCE_DIR}/clang.patch"
    ${stage_dependencies} ${game_headers} ${game_inputs})
execute_process(COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/prepare.py"
                "${tree}" --tibsun "${RA2_TIBSUN}" ${stage_options} RESULT_VARIABLE status)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "Cannot prepare engine sources")
endif()
list(TRANSFORM game_sources PREPEND "${tree}/")
set_property(SOURCE "${tree}/src/gscreen.cpp" "${tree}/src/winstub.cpp" "${tree}/src/movie.cpp"
    "${tree}/src/mainloop.cpp" "${tree}/src/wwmous.cpp" "${tree}/src/msgloop.cpp" APPEND PROPERTY INCLUDE_DIRECTORIES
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
    -fdata-sections -ffunction-sections -Wno-register -Wno-narrowing
    -Wno-microsoft -Wno-ignored-attributes -Wno-writable-strings -Wno-macro-redefined
    -Wno-address-of-temporary -Wno-invalid-source-encoding -Wno-switch
    -Wno-tautological-undefined-compare -Wno-dynamic-class-memaccess)
target_compile_definitions(ra2_legacy_flags INTERFACE NDEBUG WIN32 _WIN32_WINNT=0x0501
    NOMINMAX WIN32_LEAN_AND_MEAN WINE_UNICODE_NATIVE)
target_include_directories(ra2_legacy_flags INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/compat")
if(APPLE)
    # On a case-insensitive Mac filesystem the _WSProto.h forwarding
    # header in ../compat would include itself instead of _wsproto.h.
    target_include_directories(ra2_legacy_flags INTERFACE "${tree}/include")
endif()
target_include_directories(ra2_legacy_flags INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/../compat" "${tree}/include"
    "${tree}/include/vqalib" "${CMAKE_CURRENT_SOURCE_DIR}/../wide")
target_include_directories(ra2_legacy_flags SYSTEM INTERFACE "${RA2_WIN_HEADERS}")
if(APPLE)
    target_compile_definitions(ra2_legacy_flags INTERFACE _WIN64)
    # __FILE__ appears in a few runtime messages. Keep source locations
    # without embedding a developer's home directory or random staging path.
    target_compile_options(ra2_legacy_flags INTERFACE
        "-fmacro-prefix-map=${PROJECT_SOURCE_DIR}=."
        "-fmacro-prefix-map=${tree}=.")
    target_include_directories(ra2_legacy_flags INTERFACE "${PROJECT_SOURCE_DIR}/macos/native/gpu")
    target_link_libraries(ra2_legacy_flags INTERFACE "$<LINK_ONLY:ra2_metal>")
    target_link_options(ra2_legacy_flags INTERFACE -Wl,-dead_strip)
else()
    target_compile_options(ra2_legacy_flags INTERFACE -fno-pie)
    target_link_options(ra2_legacy_flags INTERFACE -no-pie -Wl,--gc-sections)
endif()
add_library(ra2_engine STATIC ${game_sources} components.cpp menu_backdrop.cpp screen_capture.cpp save_contents.cpp)
if(APPLE)
    file(GLOB gpu_sources CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/macos/native/gpu/*/*.cpp")
    target_sources(ra2_engine PRIVATE arm64/lcw.cpp arm64/cpu.cpp ${gpu_sources})
endif()
target_include_directories(ra2_engine PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../files")
target_include_directories(ra2_engine INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(ra2_engine PRIVATE ra2_legacy_flags)

add_library(ra2_instantiations OBJECT instantiations.cpp)
target_link_libraries(ra2_instantiations PRIVATE ra2_legacy_flags)

if(BUILD_TESTING)
    add_executable(ra2_fastmath_test fastmath_test.cpp "${tree}/src/fastmath.cpp")
    target_link_libraries(ra2_fastmath_test PRIVATE ra2_legacy_flags ra2_asm)
    add_test(NAME engine_projectile_angles COMMAND ra2_fastmath_test)
endif()

if(APPLE AND BUILD_TESTING)
    add_executable(arm64_lcw_test arm64/lcw_test.cpp)
    target_link_libraries(arm64_lcw_test PRIVATE ra2_engine ra2_legacy_flags)
    add_test(NAME arm64_lcw_round_trip COMMAND arm64_lcw_test)

    add_executable(arm64_lzo_test arm64/lzo_test.cpp)
    target_link_libraries(arm64_lzo_test PRIVATE ra2_engine ra2_legacy_flags)
    add_test(NAME arm64_lzo_map_data COMMAND arm64_lzo_test)

    add_executable(arm64_digest_test arm64/digest_test.cpp)
    target_link_libraries(arm64_digest_test PRIVATE ra2_engine ra2_legacy_flags)
    add_test(NAME arm64_digest_size COMMAND arm64_digest_test)

    add_executable(arm64_swizzle_test arm64/swizzle_test.cpp)
    target_include_directories(arm64_swizzle_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../storage")
    target_link_libraries(arm64_swizzle_test PRIVATE ra2_engine ra2_legacy_flags ra2_system ra2_storage ra2_asm)
    add_test(NAME arm64_saved_pointers COMMAND arm64_swizzle_test)

    # Keep archive and display initialization out of this in-memory decoder test.
    set(vqa_sources ${game_sources})
    list(FILTER vqa_sources INCLUDE REGEX "/src/(vqalib/[^/]+|ahandle|unvqtblc)\\.cpp$")
    add_executable(arm64_vqa_test arm64/vqa_test.cpp ${vqa_sources})
    target_link_libraries(arm64_vqa_test PRIVATE ra2_legacy_flags ra2_asm)
    add_test(NAME arm64_vqa_frames COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/arm64/vqa_frames.py" "$<TARGET_FILE:arm64_vqa_test>")
    set_tests_properties(arm64_vqa_frames PROPERTIES TIMEOUT 15)
endif()

if(APPLE)
    set(sprite_sources ${game_sources})
    list(FILTER sprite_sources INCLUDE REGEX "/src/(_alpha|_zbuffer|abuffer|zbuffer|alphalighting|convert|blit|xsurface|buff)[.]cpp$")
    set(sprite_dir "${PROJECT_SOURCE_DIR}/macos/native/gpu/sprites")
    add_executable(arm64_sprite_test EXCLUDE_FROM_ALL "${sprite_dir}/tests/differential.cpp"
        "${sprite_dir}/sprites.cpp" "${sprite_dir}/../terrain/terrain.cpp" ${sprite_sources})
    target_link_libraries(arm64_sprite_test PRIVATE ra2_legacy_flags ra2_metal)
endif()

if(APPLE)
    set(wave_sources ${game_sources})
    list(FILTER wave_sources INCLUDE REGEX "/src/(fastmath|polygon)[.]cpp$")
    set(wave_dir "${PROJECT_SOURCE_DIR}/macos/native/gpu/wave")
    add_executable(arm64_wave_test EXCLUDE_FROM_ALL "${wave_dir}/tests/differential.cpp"
        "${wave_dir}/metal_wave.cpp" ${wave_sources})
    target_link_libraries(arm64_wave_test PRIVATE ra2_legacy_flags ra2_metal ra2_asm)
    set_target_properties(arm64_sprite_test arm64_wave_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
endif()
