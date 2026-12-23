# SPDX-License-Identifier: MPL-2.0
# A program without PLUM's libraries, to test what plum_program and plum_package install
# (check_desktop_entry.cmake).
cmake_minimum_required(VERSION 3.28)
project(PlumProgramCheck VERSION 1.2.3 LANGUAGES CXX)
include(${PLUM_SOURCE_DIR}/cmake/PlumApp.cmake)

file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/main.cpp "#include <cstdio>\nint main() { std::puts(PLUM_APP_ID); }\n")
add_executable(my_program ${CMAKE_CURRENT_BINARY_DIR}/main.cpp)
plum_program(my_program ICON ${PLUM_SOURCE_DIR}/template/icon)
plum_add_assets(my_program ${PLUM_SOURCE_DIR}/assets FILES images/density.png images/rope.png)
plum_package(my_program TITLE "My program" DESCRIPTION "Tests; and more" CATEGORIES Graphics 2DGraphics)
