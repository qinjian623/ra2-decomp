# Use the engine's rasterizer without pulling in DirectDraw or a VC6 runtime.
set(raster_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(raster_generated "${CMAKE_CURRENT_BINARY_DIR}/generated")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${raster_root}/src/xsurface.cpp" "${raster_root}/include/blitblit.h")

# Extract a marked block and fail at configure time if its bounds have changed.
function(raster_slice output input first after)
    string(FIND "${${input}}" "${first}" begin)
    string(FIND "${${input}}" "${after}" end)
    if(begin LESS 0 OR end LESS_EQUAL begin)
        message(FATAL_ERROR "Cannot find the ${first} to ${after} block in ${input}")
    endif()
    math(EXPR size "${end} - ${begin}")
    string(SUBSTRING "${${input}}" ${begin} ${size} result)
    set(${output} "${result}" PARENT_SCOPE)
endfunction()

file(READ "${raster_root}/src/xsurface.cpp" raster)
raster_slice(headers raster "#include \"always.h\"" "// SYNTHETIC:")
raster_slice(assembly raster "#pragma warning(disable: 4035)" "// FUNCTION: GAMEMD 0x007BB050")
string(REPLACE "${headers}" "" raster "${raster}")
string(REPLACE "${assembly}" "" raster "${raster}")
string(REPLACE "(unsigned int)buffer & 3" "reinterpret_cast<std::uintptr_t>(buffer) & 3" raster "${raster}")
string(REPLACE "int doubled_color = (color << 16) | color" "std::uint32_t doubled_color = color * 0x10001u" raster "${raster}")
file(GENERATE OUTPUT "${raster_generated}/xsurface.inc" CONTENT "${raster}")

# Only the plain and transparent templates are needed by XSurface.
file(READ "${raster_root}/include/blitblit.h" blits)
raster_slice(blitters blits "template<class T>\nclass BlitPlain :" "template<class T>\nclass BlitPlainXlat :")
file(GENERATE OUTPUT "${raster_generated}/blitters.inc" CONTENT "${blitters}")

add_library(ra2_surface STATIC canvas.cpp)
target_compile_features(ra2_surface PUBLIC cxx_std_17)
target_compile_options(ra2_surface PRIVATE -fms-extensions)
target_include_directories(ra2_surface PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE compat "${raster_generated}" "${raster_root}/include")
if(BUILD_TESTING)
    add_executable(ra2_surface_test canvas_test.cpp)
    target_link_libraries(ra2_surface_test PRIVATE ra2_surface)
    add_test(NAME native_surface COMMAND ra2_surface_test)
    set_tests_properties(native_surface PROPERTIES TIMEOUT 15)
endif()
