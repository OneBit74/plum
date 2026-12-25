# SPDX-License-Identifier: MPL-2.0
# A project outside PLUM's build that uses its installed package, as an application would.
# tests/package/check_package.cmake installs PLUM, configures and builds this, and runs
# package_check.
cmake_minimum_required(VERSION 3.28)
project(PlumPackageCheck LANGUAGES CXX)

find_package(Plum 0.2 REQUIRED)

# Runs on the CPU only: shapes and measures text, edits text, registers ECS components.
add_executable(package_check package_check.cpp)
target_link_libraries(package_check PRIVATE Plum::plum)
plum_add_templates(package_check templates INCLUDES price.hpp)
add_subdirectory(rating)  # a widget library of somebody else's, as source
target_link_libraries(package_check PRIVATE Acme::rating)
# Off where there is no shaderc: PLUM's packages for other systems have none (tools/linux-portable-test.sh).
option(PACKAGE_CHECK_SHADERS "Compile shaders with the package's CMake function" ON)
if(PACKAGE_CHECK_SHADERS)
  plum_add_shaders(package_check shaders)
  target_compile_definitions(package_check PRIVATE PACKAGE_CHECK_SHADERS)
endif()
if(EMSCRIPTEN)
  # Run by node, reading the font from the real file system.
  target_link_options(package_check PRIVATE -sNODERAWFS=1 -sALLOW_MEMORY_GROWTH=1)
endif()

# A UI with neither widgets nor templates: the program links only the core.
set(PLUM_SOURCE_DIR "" CACHE PATH "PLUM's source tree (for the core program, the calculator example)")
add_executable(core_check ${PLUM_SOURCE_DIR}/tests/core_program/core_program.cpp)
target_link_libraries(core_check PRIVATE Plum::ui_core)
if(EMSCRIPTEN)
  target_link_options(core_check PRIVATE -sALLOW_MEMORY_GROWTH=1)
endif()

# A whole application (window, renderer, fonts, widgets): built and linked, not run.
add_executable(calculator ${PLUM_SOURCE_DIR}/examples/calculator/main.cpp)
target_link_libraries(calculator PRIVATE Plum::plum)
plum_program(calculator ICON ${PLUM_SOURCE_DIR}/logo/icon)
plum_add_assets(calculator ${PLUM_SOURCE_DIR}/assets FILES fonts/Inter-Regular.ttf fonts/LICENSE.txt)

# The project template (template/), built as a new project would: its own find_package(Plum).
if(PLUM_SOURCE_DIR AND EXISTS ${PLUM_SOURCE_DIR}/template/CMakeLists.txt)
  add_subdirectory(${PLUM_SOURCE_DIR}/template template)
endif()
