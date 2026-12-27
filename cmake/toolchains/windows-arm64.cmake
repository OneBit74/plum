# SPDX-License-Identifier: MPL-2.0
# Compiles for Windows on ARM (ARM64) with llvm-mingw. Used by the "windows-arm64" CMake preset, and by projects
# using a PLUM built with it. Its settings, PLUM_LLVM_MINGW among them: windows-llvm-mingw.cmake.
# CMake's own name for it on such a PC
set(CMAKE_SYSTEM_PROCESSOR ARM64)
set(_target aarch64-w64-mingw32)
include("${CMAKE_CURRENT_LIST_DIR}/windows-llvm-mingw.cmake")
