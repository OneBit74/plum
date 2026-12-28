# SPDX-License-Identifier: MPL-2.0
# A program that gets its widgets from libraries: one that has assets and a notice of its own
# and links another (widget-template/). check_package.cmake looks at what is installed, and runs
# the program, which looks for the files as its code finds them.
cmake_minimum_required(VERSION 3.28)
project(LibraryCheck VERSION 1.0 LANGUAGES CXX)

add_subdirectory(${PLUM_SOURCE_DIR}/widget-template widget-template)
add_library(test_notes INTERFACE)
plum_widget_library(test_notes ALIAS Test::notes PLUM 0.3 ASSETS notes/assets NOTICES notes/COPYING)
target_link_libraries(test_notes INTERFACE My::widgets)

add_executable(library_check main.cpp)
plum_program(library_check CONSOLE)
plum_add_assets(library_check ${PLUM_SOURCE_DIR}/assets FILES fonts/Inter-Regular.ttf fonts/LICENSE.txt)
plum_package(library_check)
target_link_libraries(library_check PRIVATE Test::notes Plum::words_thai Plum::testing)  # last: the order does not matter
if(EMSCRIPTEN)
  target_link_options(library_check PRIVATE -sALLOW_MEMORY_GROWTH=1)
endif()
