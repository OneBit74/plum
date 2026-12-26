# SPDX-License-Identifier: MIT-0
# The windows and their physics, without the program's window: tests/gravity_test.cpp uses them too.
add_library(gravity_scene STATIC dial.cpp physics.cpp windows.cpp)
target_include_directories(gravity_scene PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(gravity_scene PUBLIC plum_ecs)
plum_target_defaults(gravity_scene)

add_executable(gravity main.cpp)
target_link_libraries(gravity PRIVATE gravity_scene plum_app plum_assets plum_ecs plum_platform plum_render)
plum_program(gravity ICON ${PROJECT_SOURCE_DIR}/logo/icon)
plum_add_assets(gravity ${PROJECT_SOURCE_DIR}/assets FILES fonts/Inter-Regular.ttf fonts/LICENSE.txt)
if(EMSCRIPTEN)
  set_target_properties(gravity PROPERTIES SUFFIX ".html")
  target_link_options(gravity PRIVATE -sALLOW_MEMORY_GROWTH=1 -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2
    "--shell-file=${PROJECT_SOURCE_DIR}/sandbox/web/shell.html")
endif()
plum_target_defaults(gravity)
