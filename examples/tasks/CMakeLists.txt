# SPDX-License-Identifier: MIT-0
# What is in the window, without the window: the test uses it too.
add_library(tasks_scene STATIC todo.cpp)
target_include_directories(tasks_scene PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(tasks_scene PUBLIC plum)
plum_target_defaults(tasks_scene)

add_executable(tasks main.cpp)
target_link_libraries(tasks PRIVATE tasks_scene plum)
plum_program(tasks ICON ${PROJECT_SOURCE_DIR}/logo/icon)
plum_add_templates(tasks templates NAME my_app_templates)  # the name it has in the tutorial
plum_add_assets(tasks ${PROJECT_SOURCE_DIR}/assets FILES fonts/Inter-Regular.ttf fonts/LICENSE.txt images/plum.png)
if(EMSCRIPTEN)
  set_target_properties(tasks PROPERTIES SUFFIX ".html")
  target_link_options(tasks PRIVATE -sALLOW_MEMORY_GROWTH=1 -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2
    "--shell-file=${PROJECT_SOURCE_DIR}/sandbox/web/shell.html")
endif()
plum_target_defaults(tasks)

# Lesson 22 of the tutorial: uses the app without a window.
if(PLUM_BUILD_TESTS AND NOT EMSCRIPTEN)
  add_executable(tasks_test todo_test.cpp)
  target_link_libraries(tasks_test PRIVATE tasks_scene plum plum_testing)
  plum_add_templates(tasks_test templates NAME my_app_templates)
  plum_target_defaults(tasks_test)
  add_test(NAME tasks_example COMMAND tasks_test)
endif()
