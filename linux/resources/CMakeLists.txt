find_program(RA2_LLVM_RC llvm-rc)
if(APPLE)
    set(RA2_COMPILED_RESOURCES "" CACHE FILEPATH "gamemd.res compiled from linux/resources/game.rc")
endif()
if(NOT RA2_LLVM_RC AND NOT RA2_COMPILED_RESOURCES)
    message(FATAL_ERROR "Install llvm-rc or provide its path with -DRA2_LLVM_RC")
endif()
find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)

set(rc_dir "${CMAKE_CURRENT_SOURCE_DIR}/../../src/resources")
set(binary "${CMAKE_CURRENT_BINARY_DIR}/gamemd.res")
set(embedded "${CMAKE_CURRENT_BINARY_DIR}/gamemd.inc")
if(APPLE AND RA2_COMPILED_RESOURCES)
    add_custom_command(OUTPUT "${binary}"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${RA2_COMPILED_RESOURCES}" "${binary}"
        DEPENDS "${RA2_COMPILED_RESOURCES}" VERBATIM)
else()
    add_custom_command(OUTPUT "${binary}"
    COMMAND "${RA2_LLVM_RC}" /X /C 1252 /I "${RA2_WIN_HEADERS}" /I "${rc_dir}"
            /FO "${binary}" "${CMAKE_CURRENT_SOURCE_DIR}/game.rc"
    DEPENDS game.rc "${rc_dir}/gamemd.rc" "${rc_dir}/resource_ids.h" "${RA2_WIN_HEADERS}/winresrc.h"
    VERBATIM)
endif()
add_custom_command(OUTPUT "${embedded}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/embed.py" "${binary}" "${embedded}"
    DEPENDS embed.py "${binary}"
    VERBATIM)
add_library(ra2_resources STATIC resources.cpp "${embedded}")
target_include_directories(ra2_resources PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(ra2_resources PUBLIC ra2_handles PRIVATE ra2_system)
if(BUILD_TESTING)
    add_executable(resources_test test.cpp)
    target_include_directories(resources_test PRIVATE "${rc_dir}")
    target_link_libraries(resources_test PRIVATE ra2_resources)
    add_test(NAME linux_resources COMMAND resources_test "${binary}")
endif()
