# SPDX-License-Identifier: MPL-2.0
# What the toolchain files for Windows share (windows-x86_64.cmake, windows-arm64.cmake; projects
# name one of those): compiles with llvm-mingw (clang, lld, libc++, the mingw-w64 headers and
# the UCRT), on Linux, macOS and Windows itself. They are part of PLUM's package, which they then
# find. Set by them: CMAKE_SYSTEM_PROCESSOR, and _target, the compiler's name for it.
#
# PLUM_LLVM_MINGW: the toolchain's directory, a CMake or environment variable
# (`nix develop .#windows` and `.#windows-arm64` set it, see nix/llvm-mingw.nix; on Windows, where
# its archive was unpacked).
# PLUM_WINE: optional; the Wine program that runs the tests (cross-compiling emulator).
set(CMAKE_SYSTEM_NAME Windows)

if(NOT PLUM_LLVM_MINGW)
  set(PLUM_LLVM_MINGW "$ENV{PLUM_LLVM_MINGW}")
endif()
if(NOT PLUM_LLVM_MINGW)
  message(FATAL_ERROR "PLUM_LLVM_MINGW is not set: pass the directory llvm-mingw was unpacked to, "
    "or configure inside `nix develop .#windows` (ARM64: `.#windows-arm64`)")
endif()
file(TO_CMAKE_PATH "${PLUM_LLVM_MINGW}" PLUM_LLVM_MINGW)
# try_compile projects read this file again.
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES PLUM_LLVM_MINGW)

set(_exe)
if(CMAKE_HOST_WIN32)
  set(_exe .exe)
endif()
set(CMAKE_C_COMPILER "${PLUM_LLVM_MINGW}/bin/${_target}-clang${_exe}")
set(CMAKE_CXX_COMPILER "${PLUM_LLVM_MINGW}/bin/${_target}-clang++${_exe}")
set(CMAKE_RC_COMPILER "${PLUM_LLVM_MINGW}/bin/${_target}-windres${_exe}")
if(NOT EXISTS "${CMAKE_CXX_COMPILER}")
  message(FATAL_ERROR "PLUM_LLVM_MINGW is \"${PLUM_LLVM_MINGW}\", but there is no ${CMAKE_CXX_COMPILER}")
endif()

# libc++, libunwind and winpthreads inside the .exe: it runs on a PC without extra DLLs.
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static")

# No C++ modules are used, so no dependency scan.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

# Libraries, headers and packages only for the target, programs only from this machine.
list(APPEND CMAKE_FIND_ROOT_PATH "${PLUM_LLVM_MINGW}/${_target}")
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/../PlumConfig.cmake")
  # This file is the one in PLUM's package (lib/cmake/Plum/toolchains).
  get_filename_component(_plum "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
  list(APPEND CMAKE_FIND_ROOT_PATH "${_plum}")
  list(APPEND CMAKE_PREFIX_PATH "${_plum}")
endif()
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

if(NOT "$ENV{PLUM_WINE}" STREQUAL "")
  set(CMAKE_CROSSCOMPILING_EMULATOR "$ENV{PLUM_WINE}")
endif()
