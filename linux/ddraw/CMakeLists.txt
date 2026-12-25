# Only the declarations come from Wine. No Wine library is linked.
add_library(ra2_ddraw STATIC ddraw.cpp)
target_include_directories(ra2_ddraw PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(ra2_ddraw PRIVATE ra2_platform_flags)
target_compile_definitions(ra2_ddraw PRIVATE DIRECTDRAW_VERSION=0x0300)

if(APPLE)
    target_link_libraries(ra2_ddraw PRIVATE ra2_metal)
endif()

if(BUILD_TESTING)
    add_executable(ddraw_test ddraw_test.cpp)
    target_link_libraries(ddraw_test PRIVATE ra2_ddraw ra2_platform_flags SDL3::SDL3)
    target_compile_definitions(ddraw_test PRIVATE DIRECTDRAW_VERSION=0x0300)
    add_test(NAME native_ddraw COMMAND ddraw_test)
    set_tests_properties(native_ddraw PROPERTIES
        ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_RENDER_DRIVER=software" TIMEOUT 20)
endif()

# Keep the original engine's forced headers local to the drawing test.
if(TARGET ra2_legacy_flags)
    add_library(ra2_dsurface_check OBJECT dsurface_test.cpp)
    target_link_libraries(ra2_dsurface_check PRIVATE ra2_legacy_flags)
    target_sources(ra2_ddraw PRIVATE $<TARGET_OBJECTS:ra2_dsurface_check>)
endif()
