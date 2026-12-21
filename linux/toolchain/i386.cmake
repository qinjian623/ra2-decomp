# SPDX-License-Identifier: GPL-3.0-or-later
# Use the host Clang and binutils to produce ELF i386 executables.
set(CMAKE_CXX_COMPILER clang++ CACHE STRING "Host Clang C++ compiler")
get_filename_component(_ra2_build "${CMAKE_CURRENT_LIST_DIR}/../../build" ABSOLUTE)
set(RA2_LINUX_DEPS "${_ra2_build}/linux-deps" CACHE PATH "Output of linux/toolchain/bootstrap.py")
option(RA2_SYSTEM_MULTILIB "Use host i386 C++ and SDL3 instead of a private sysroot" OFF)
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES RA2_LINUX_DEPS RA2_SYSTEM_MULTILIB)

set(CMAKE_CXX_FLAGS_INIT "-m32")
if(RA2_SYSTEM_MULTILIB)
    foreach(_dir /usr/lib32/cmake/SDL3 /usr/lib/i386-linux-gnu/cmake/SDL3)
        if(EXISTS "${_dir}/SDL3Config.cmake")
            set(SDL3_DIR "${_dir}" CACHE PATH "i386 SDL3 package directory")
            break()
        endif()
    endforeach()
else()
    set(_root "${RA2_LINUX_DEPS}/multilib")
    set(_lib "${_root}/usr/lib32")
    # GNU ld writes unescaped spaces in link.d, making every executable
    # relink on each build. Let CMake track dependencies for these paths.
    if(_root MATCHES " ")
        set(CMAKE_LINK_DEPENDS_USE_LINKER FALSE)
    endif()
    if(NOT EXISTS "${_lib}/ld-linux.so.2")
        message(FATAL_ERROR "Missing ${_lib}/ld-linux.so.2. Run linux/toolchain/bootstrap.py or use -DRA2_SYSTEM_MULTILIB=ON")
    endif()
    string(APPEND CMAKE_CXX_FLAGS_INIT " --sysroot=\"${_root}\" --gcc-toolchain=\"${_root}/usr\" -B\"${_lib}/\"")
    # Keep the ELF interpreter and indirect dependencies (including X11)
    # inside the private sysroot also when /lib/ld-linux.so.2 is absent.
    set(CMAKE_EXE_LINKER_FLAGS_INIT "-L\"${_lib}\" \"-Wl,--dynamic-linker=${_lib}/ld-linux.so.2,--disable-new-dtags,-rpath,${_lib}\"")
    set(SDL3_DIR "${_lib}/cmake/SDL3" CACHE PATH "i386 SDL3 package directory")
endif()

# Local values remain overridable by callers with installed development headers.
if(IS_DIRECTORY "${RA2_LINUX_DEPS}/engine")
    set(RA2_WIN_HEADERS "${RA2_LINUX_DEPS}/engine/usr/include/wine/windows" CACHE PATH "Wine SDK headers")
    set(RA2_UASM "${RA2_LINUX_DEPS}/engine/usr/bin/uasm" CACHE FILEPATH "Linux UASM")
endif()
if(IS_DIRECTORY "${RA2_LINUX_DEPS}/tibsun/code")
    set(RA2_TIBSUN "${RA2_LINUX_DEPS}/tibsun/code" CACHE PATH "TibSun source headers")
endif()
