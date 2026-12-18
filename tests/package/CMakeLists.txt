# A project outside PLUM's build that uses its installed package, as an application would.
# tests/package/check_package.cmake installs PLUM, configures and builds this, and runs
# package_check.
cmake_minimum_required(VERSION 3.28)
project(PlumPackageCheck LANGUAGES CXX)

if(APPLE)
  # As in PLUM's own build: under nix CMake finds the unwrapped clang-scan-deps, which
  # lacks libc++'s include paths.
  set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
endif()

find_package(Plum 0.1 REQUIRED)

# Runs on the CPU only: shapes and measures text, lays out a few entities.
add_executable(package_check package_check.cpp)
target_link_libraries(package_check PRIVATE Plum::plum)

# A whole application (window, renderer, fonts, widgets): built and linked, not run.
set(PLUM_SOURCE_DIR "" CACHE PATH "PLUM's source tree (for the calculator example)")
add_executable(calculator ${PLUM_SOURCE_DIR}/examples/calculator/main.cpp)
target_link_libraries(calculator PRIVATE Plum::plum)
target_compile_definitions(calculator PRIVATE CALCULATOR_ASSETS_DIR="${PLUM_SOURCE_DIR}/assets")
