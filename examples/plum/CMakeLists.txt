# SPDX-License-Identifier: MIT-0
# The target is not called "plum": that is the library target linking the whole engine.
add_executable(plum_fruit main.cpp)
target_link_libraries(plum_fruit PRIVATE plum_app plum_ecs plum_platform plum_render)
plum_program(plum_fruit ICON ${PROJECT_SOURCE_DIR}/sandbox/icon)
if(EMSCRIPTEN)
  set_target_properties(plum_fruit PROPERTIES SUFFIX ".html")
  target_link_options(plum_fruit PRIVATE -sALLOW_MEMORY_GROWTH=1 -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2
    "--shell-file=${PROJECT_SOURCE_DIR}/sandbox/web/shell.html")
endif()
plum_target_defaults(plum_fruit)
