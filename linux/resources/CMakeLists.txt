find_program(RA2_LLVM_RC llvm-rc)
if(NOT RA2_LLVM_RC)
    message(FATAL_ERROR "Install llvm-rc or provide its path with -DRA2_LLVM_RC")
endif()
find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)

set(rc_dir "${CMAKE_CURRENT_SOURCE_DIR}/../../src/resources")
set(binary "${CMAKE_CURRENT_BINARY_DIR}/gamemd.res")
set(embedded "${CMAKE_CURRENT_BINARY_DIR}/gamemd.inc")
add_custom_command(OUTPUT "${embedded}" "${binary}"
    COMMAND "${RA2_LLVM_RC}" /X /C 1252 /I "${RA2_WIN_HEADERS}" /I "${rc_dir}"
            /FO "${binary}" "${CMAKE_CURRENT_SOURCE_DIR}/game.rc"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/embed.py" "${binary}" "${embedded}"
    DEPENDS embed.py game.rc "${rc_dir}/gamemd.rc" "${rc_dir}/resource_ids.h" "${RA2_WIN_HEADERS}/winresrc.h"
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
