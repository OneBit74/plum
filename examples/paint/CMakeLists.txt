# SPDX-License-Identifier: MIT-0
add_executable(paint main.cpp)
target_link_libraries(paint PRIVATE plum_app plum_assets plum_ecs plum_platform plum_render)
plum_program(paint ICON ${PROJECT_SOURCE_DIR}/sandbox/icon)
plum_add_assets(paint ${PROJECT_SOURCE_DIR}/assets FILES fonts/Inter-Regular.ttf fonts/LICENSE.txt)
if(EMSCRIPTEN)
  set_target_properties(paint PROPERTIES SUFFIX ".html")
  target_link_options(paint PRIVATE -sALLOW_MEMORY_GROWTH=1 -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2
    "--shell-file=${PROJECT_SOURCE_DIR}/sandbox/web/shell.html")
endif()
plum_target_defaults(paint)
