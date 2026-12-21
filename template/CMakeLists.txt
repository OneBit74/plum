cmake_minimum_required(VERSION 3.28)
project(my_app VERSION 0.1.0 LANGUAGES CXX)

if(APPLE OR EMSCRIPTEN)
  # No C++ modules are used. Under nix on macOS CMake finds an unwrapped clang-scan-deps
  # that lacks libc++'s include paths, so skip the scan (as PLUM's own build does).
  set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
endif()

# PLUM's installed package (CMAKE_PREFIX_PATH must reach it; the nix shell does that).
# It also finds PLUM's dependencies again (flecs, Fruit, bgfx, GLFW, ...).
find_package(Plum 0.1 REQUIRED)

# Where the program reads its font and other assets. Defaults to the source tree, which is
# right for running from the build directory; the nix package points it at the installed copy.
set(MY_APP_ASSETS_DIR "${PROJECT_SOURCE_DIR}/assets" CACHE PATH "Directory with fonts/ and other assets")

add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE Plum::plum)  # C++26 comes with it
target_compile_definitions(my_app PRIVATE MY_APP_ASSETS_DIR="${MY_APP_ASSETS_DIR}")

include(GNUInstallDirs)
install(TARGETS my_app RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY assets/ DESTINATION ${CMAKE_INSTALL_DATADIR}/my_app/assets)
