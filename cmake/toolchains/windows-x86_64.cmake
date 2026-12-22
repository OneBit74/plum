# SPDX-License-Identifier: MPL-2.0
# Cross-compiles for Windows x86_64 with llvm-mingw (clang, lld, libc++, the mingw-w64
# headers and the UCRT). Used by the "windows" CMake preset, and by projects using a PLUM
# built with it.
#
# PLUM_LLVM_MINGW: the toolchain's directory, a CMake or environment variable
# (`nix develop .#windows` sets it, see nix/llvm-mingw.nix).
# PLUM_WINE: optional; the Wine program that runs the tests (cross-compiling emulator).
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

if(NOT PLUM_LLVM_MINGW)
  set(PLUM_LLVM_MINGW "$ENV{PLUM_LLVM_MINGW}")
endif()
if(NOT PLUM_LLVM_MINGW)
  message(FATAL_ERROR "PLUM_LLVM_MINGW is not set: configure inside `nix develop .#windows`")
endif()
# try_compile projects read this file again.
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES PLUM_LLVM_MINGW)

set(_target x86_64-w64-mingw32)
set(CMAKE_C_COMPILER "${PLUM_LLVM_MINGW}/bin/${_target}-clang")
set(CMAKE_CXX_COMPILER "${PLUM_LLVM_MINGW}/bin/${_target}-clang++")
set(CMAKE_RC_COMPILER "${PLUM_LLVM_MINGW}/bin/${_target}-windres")

# libc++, libunwind and winpthreads inside the .exe: it runs on a PC without extra DLLs.
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static")

# No C++ modules are used, so no dependency scan.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

# Libraries, headers and packages only for the target, programs only from this machine.
list(APPEND CMAKE_FIND_ROOT_PATH "${PLUM_LLVM_MINGW}/${_target}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

if(NOT "$ENV{PLUM_WINE}" STREQUAL "")
  set(CMAKE_CROSSCOMPILING_EMULATOR "$ENV{PLUM_WINE}")
endif()
