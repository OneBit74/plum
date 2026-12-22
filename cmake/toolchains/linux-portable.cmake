# SPDX-License-Identifier: MPL-2.0
# Builds Linux programs for Debian 12 and newer distributions (glibc 2.36) with clang, lld, a
# Debian 12 sysroot and libc++ inside the programs (nix/linux-portable.nix). Used by the
# "linux-portable" CMake presets, on macOS and Linux, for x86_64 and ARM.
#
# PLUM_LINUX_TOOLCHAIN: the toolchain's directory, a CMake or environment variable
# (`nix develop .#linux-portable` and `.#linux-portable-arm64` set it).
if(NOT PLUM_LINUX_TOOLCHAIN)
  set(PLUM_LINUX_TOOLCHAIN "$ENV{PLUM_LINUX_TOOLCHAIN}")
endif()
if(NOT PLUM_LINUX_TOOLCHAIN)
  message(FATAL_ERROR "PLUM_LINUX_TOOLCHAIN is not set: configure inside `nix develop .#linux-portable`")
endif()
# try_compile projects read this file again.
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES PLUM_LINUX_TOOLCHAIN)

file(STRINGS "${PLUM_LINUX_TOOLCHAIN}/triple" _target LIMIT_COUNT 1)
string(REGEX REPLACE "-.*" "" _processor "${_target}")
# Setting the system name makes this a cross build even on Linux: what is built here must not
# pick up the machine's own libraries.
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR ${_processor})
set(PLUM_LINUX_PORTABLE ON)

set(CMAKE_SYSROOT "${PLUM_LINUX_TOOLCHAIN}/sysroot")
set(CMAKE_C_COMPILER "${PLUM_LINUX_TOOLCHAIN}/bin/clang")
set(CMAKE_CXX_COMPILER "${PLUM_LINUX_TOOLCHAIN}/bin/clang++")
set(CMAKE_C_COMPILER_TARGET ${_target})
set(CMAKE_CXX_COMPILER_TARGET ${_target})
foreach(_tool AR RANLIB STRIP OBJCOPY READELF)
  string(TOLOWER ${_tool} _name)
  set(CMAKE_${_tool} "${PLUM_LINUX_TOOLCHAIN}/bin/llvm-${_name}" CACHE FILEPATH "")
endforeach()

set(CMAKE_C_FLAGS_INIT "-resource-dir=${PLUM_LINUX_TOOLCHAIN}/resource")
set(CMAKE_CXX_FLAGS_INIT "-resource-dir=${PLUM_LINUX_TOOLCHAIN}/resource -stdlib=libc++")
# libc++ exists here as a static library only; GCC's unwinder is linked statically too. What
# stays dynamic is what must be the running system's: the C library, X11 and OpenGL.
# nixpkgs' clang names no dynamic linker (its wrapper does); without one a program crashes as
# it starts. These are the paths every distribution has.
if(_processor STREQUAL "aarch64")
  set(_loader /lib/ld-linux-aarch64.so.1)
else()
  set(_loader /lib64/ld-linux-x86-64.so.2)
endif()
set(CMAKE_EXE_LINKER_FLAGS_INIT
    "--ld-path=${PLUM_LINUX_TOOLCHAIN}/bin/ld.lld -Wl,--dynamic-linker=${_loader} -static-libgcc -Wl,--as-needed -Wl,-z,relro,-z,now")

# No C++ modules are used, so no dependency scan.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

# Libraries, headers and packages only for the target, programs only from this machine.
# /usr is the sysroot's; nixpkgs' CMake does not look there by itself.
list(APPEND CMAKE_SYSTEM_PREFIX_PATH /usr)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
