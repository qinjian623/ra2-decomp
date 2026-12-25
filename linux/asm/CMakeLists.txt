add_library(ra2_shroud OBJECT shroud.cpp)
target_link_libraries(ra2_shroud PRIVATE ra2_legacy_flags)

if(APPLE)
    find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)
    set(tables "${CMAKE_CURRENT_BINARY_DIR}/fastmath_tables.cpp")
    set(state "${CMAKE_CURRENT_BINARY_DIR}/iso_state.h")
    add_custom_command(OUTPUT "${tables}" "${state}"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/portable_data.py"
            "${PROJECT_SOURCE_DIR}/src" "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS portable_data.py "${PROJECT_SOURCE_DIR}/src/asmdata/fastmathtab.asm"
            "${PROJECT_SOURCE_DIR}/src/isotype.cpp"
        VERBATIM)
    add_library(ra2_asm STATIC portable.cpp voxel.cpp palette.cpp interpolate.cpp
        vqa_video.cpp vqa_audio.cpp "${tables}" "${state}")
    target_include_directories(ra2_asm PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    target_link_libraries(ra2_asm PRIVATE ra2_legacy_flags)
    if(BUILD_TESTING)
        add_executable(ra2_asm_test portable_test.cpp)
        add_dependencies(ra2_asm_test ra2_asm)
        target_include_directories(ra2_asm_test PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
        target_link_libraries(ra2_asm_test PRIVATE ra2_asm ra2_legacy_flags)
        add_test(NAME engine_assembly COMMAND ra2_asm_test)
        set_tests_properties(engine_assembly PROPERTIES TIMEOUT 15)
    endif()
    return()
endif()

find_program(RA2_UV uv)
find_program(RA2_UASM uasm HINTS "${PROJECT_SOURCE_DIR}/build/asm-port/usr/bin")
if(NOT RA2_UV OR NOT RA2_UASM)
    message(FATAL_ERROR "The i386 assembly needs uv and UASM (set RA2_UASM to its executable)")
endif()
file(GLOB_RECURSE asm_sources CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/src/*.asm")
set(archive "${CMAKE_CURRENT_BINARY_DIR}/libra2asm.a")
set(asm_outputs "${archive}")
if(BUILD_TESTING)
    set(asm_test --test)
    list(APPEND asm_outputs "${CMAKE_CURRENT_BINARY_DIR}/asm-test")
    add_test(NAME engine_assembly COMMAND "${CMAKE_CURRENT_BINARY_DIR}/asm-test")
    set_tests_properties(engine_assembly PROPERTIES TIMEOUT 15)
endif()
add_custom_command(OUTPUT ${asm_outputs}
    COMMAND "${RA2_UV}" run --frozen linux/asm/build_i386.py
        --out "${CMAKE_CURRENT_BINARY_DIR}" --uasm "${RA2_UASM}" --tibsun "${RA2_TIBSUN}" ${asm_test}
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    DEPENDS build_i386.py iso_bridge.cpp test.cpp shroud.h ${asm_sources}
        "${PROJECT_SOURCE_DIR}/src/isotype.cpp" "${PROJECT_SOURCE_DIR}/tools/exelink/build.py"
        "${RA2_TIBSUN}/difftb.inc" "${RA2_TIBSUN}/indextb.inc" "${RA2_TIBSUN}/nybbtb.inc"
    VERBATIM)
add_custom_target(ra2_asm_build ALL DEPENDS ${asm_outputs})
add_library(ra2_asm STATIC IMPORTED GLOBAL)
set_target_properties(ra2_asm PROPERTIES IMPORTED_LOCATION "${archive}")
add_dependencies(ra2_asm ra2_asm_build)
