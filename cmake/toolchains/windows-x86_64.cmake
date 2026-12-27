# SPDX-License-Identifier: MPL-2.0
# Compiles for Windows x86_64 with llvm-mingw. Used by the "windows" CMake preset, and by projects
# using a PLUM built with it. Its settings, PLUM_LLVM_MINGW among them: windows-llvm-mingw.cmake.
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(_target x86_64-w64-mingw32)
include("${CMAKE_CURRENT_LIST_DIR}/windows-llvm-mingw.cmake")
