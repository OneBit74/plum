# SPDX-License-Identifier: MPL-2.0
# A program without PLUM's libraries, to test what plum_program and plum_package install
# (check_desktop_entry.cmake, check_mac_bundle.cmake). With an argument it prints where its assets are.
cmake_minimum_required(VERSION 3.28)
project(PlumProgramCheck VERSION 1.2.3 LANGUAGES CXX)
include(${PLUM_SOURCE_DIR}/cmake/PlumApp.cmake)
set(PROGRAM_TITLE "My program" CACHE STRING "")

file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/main.cpp "#include <cstdio>\nint main(int count, char**) { std::puts(count > 1 ? PLUM_APP_ASSETS_DIR : PLUM_APP_ID); }\n")
add_executable(my_program ${CMAKE_CURRENT_BINARY_DIR}/main.cpp)
plum_program(my_program ICON ${PLUM_SOURCE_DIR}/template/icon)
plum_add_assets(my_program ${PLUM_SOURCE_DIR}/assets FILES images/density.png images/rope.png)
if(SIGN)
  plum_sign_mac_app(my_program)
endif()
plum_package(my_program TITLE "${PROGRAM_TITLE}" DESCRIPTION "Tests; and more" CATEGORIES Graphics 2DGraphics)
