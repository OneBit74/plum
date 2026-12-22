# SPDX-License-Identifier: MPL-2.0
# A project outside PLUM's build that uses its installed package, as an application would.
# tests/package/check_package.cmake installs PLUM, configures and builds this, and runs
# package_check.
cmake_minimum_required(VERSION 3.28)
project(PlumPackageCheck LANGUAGES CXX)

if(APPLE OR EMSCRIPTEN)
  # As in PLUM's own build (no C++ modules are used): under nix on macOS CMake finds the
  # unwrapped clang-scan-deps, which lacks libc++'s include paths, and nixpkgs' Emscripten
  # has no emscan-deps.
  set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
endif()

find_package(Plum 0.1 REQUIRED)

# Runs on the CPU only: shapes and measures text, edits text, registers ECS components.
add_executable(package_check package_check.cpp)
target_link_libraries(package_check PRIVATE Plum::plum)
plum_add_templates(package_check templates INCLUDES price.hpp)
if(EMSCRIPTEN)
  # Run by node, reading the font from the real file system.
  target_link_options(package_check PRIVATE -sNODERAWFS=1 -sALLOW_MEMORY_GROWTH=1)
endif()

# A whole application (window, renderer, fonts, widgets): built and linked, not run.
set(PLUM_SOURCE_DIR "" CACHE PATH "PLUM's source tree (for the calculator example)")
add_executable(calculator ${PLUM_SOURCE_DIR}/examples/calculator/main.cpp)
target_link_libraries(calculator PRIVATE Plum::plum)
target_compile_definitions(calculator PRIVATE CALCULATOR_ASSETS_DIR="${PLUM_SOURCE_DIR}/assets")

# The project template (template/), built as a new project would: its own find_package(Plum).
if(PLUM_SOURCE_DIR AND EXISTS ${PLUM_SOURCE_DIR}/template/CMakeLists.txt)
  add_subdirectory(${PLUM_SOURCE_DIR}/template template)
endif()
