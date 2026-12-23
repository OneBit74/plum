# SPDX-License-Identifier: MIT-0
add_executable(calculator main.cpp)
target_link_libraries(calculator PRIVATE plum_app plum_assets plum_ecs plum_platform plum_render)
plum_program(calculator ICON ${PROJECT_SOURCE_DIR}/sandbox/icon)
plum_add_assets(calculator ${PROJECT_SOURCE_DIR}/assets FILES fonts/Inter-Regular.ttf fonts/LICENSE.txt)
if(EMSCRIPTEN)
  set_target_properties(calculator PROPERTIES SUFFIX ".html")
  target_link_options(calculator PRIVATE -sALLOW_MEMORY_GROWTH=1 -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2
    "--shell-file=${PROJECT_SOURCE_DIR}/sandbox/web/shell.html")
endif()
plum_target_defaults(calculator)
