# SPDX-License-Identifier: MIT-0
# What is in the window, without the window: the tutorial and tests/todo_test.cpp use it too.
add_library(todo_scene STATIC todo.cpp)
target_include_directories(todo_scene PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(todo_scene PUBLIC plum_ecs)
plum_target_defaults(todo_scene)

add_executable(todo main.cpp)
target_link_libraries(todo PRIVATE todo_scene plum)
plum_program(todo ICON ${PROJECT_SOURCE_DIR}/sandbox/icon)
plum_add_assets(todo ${PROJECT_SOURCE_DIR}/assets FILES fonts/Inter-Regular.ttf fonts/LICENSE.txt)
if(EMSCRIPTEN)
  set_target_properties(todo PROPERTIES SUFFIX ".html")
  target_link_options(todo PRIVATE -sALLOW_MEMORY_GROWTH=1 -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2
    "--shell-file=${PROJECT_SOURCE_DIR}/sandbox/web/shell.html")
endif()
plum_target_defaults(todo)
