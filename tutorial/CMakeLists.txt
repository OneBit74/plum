# SPDX-License-Identifier: MIT-0
# The tutorial without its window: tests/tutorial_test.cpp runs it too. The lessons' texts are
# compiled in (#embed in lessons.cpp).
add_library(tutorial_scene STATIC
  logo.cpp markdown.cpp lessons.cpp find.cpp tutorial.cpp
  lessons/01_what_a_ui_is.cpp lessons/02_answers.cpp lessons/03_entities_and_components.cpp
  lessons/04_boxes_text_colors.cpp lessons/05_layout.cpp lessons/06_clicks_and_events.cpp
  lessons/07_state_and_bindings.cpp lessons/08_text_fields_and_keyboard.cpp
  lessons/09_lists_and_scrolling.cpp lessons/10_themes.cpp lessons/11_the_finished_app.cpp
  lessons/13_keeping_data.cpp lessons/14_undo.cpp lessons/15_images.cpp
  lessons/16_building_blocks.cpp lessons/17_templates.cpp lessons/18_behaviors.cpp
  lessons/19_template_files.cpp lessons/20_animation.cpp lessons/21_for_everyone.cpp)
target_include_directories(tutorial_scene PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(tutorial_scene PUBLIC plum_ecs plum_settings todo_scene)
plum_target_defaults(tutorial_scene)

# The app of part two, examples/tasks, for the lessons that run it. Its namespace is that of
# examples/todo, whose app the lessons of part one run: here it gets another.
add_library(tutorial_tasks_app STATIC lessons/tasks_app.cpp ${PROJECT_SOURCE_DIR}/examples/tasks/todo.cpp)
target_compile_definitions(tutorial_tasks_app PRIVATE todo=tasks_app)
target_include_directories(tutorial_tasks_app PRIVATE ${PROJECT_SOURCE_DIR}/examples/tasks)
target_link_libraries(tutorial_tasks_app PRIVATE plum)
plum_add_templates(tutorial_tasks_app ${PROJECT_SOURCE_DIR}/examples/tasks/templates NAME tasks_app_templates)
plum_target_defaults(tutorial_tasks_app)
target_link_libraries(tutorial_scene PUBLIC tutorial_tasks_app)
file(GLOB lesson_texts CONFIGURE_DEPENDS lessons/*.md)
set_source_files_properties(lessons.cpp PROPERTIES
  OBJECT_DEPENDS "${lesson_texts}"
  COMPILE_OPTIONS -Wno-c23-extensions)  # clang still calls C++26's #embed an extension
# Lesson 19 switches between the first template files and those of the finished app.
file(GLOB lesson_templates CONFIGURE_DEPENDS lessons/first_templates/*.plum ${PROJECT_SOURCE_DIR}/examples/tasks/templates/*.plum)
set_source_files_properties(lessons/19_template_files.cpp PROPERTIES
  OBJECT_DEPENDS "${lesson_templates}"
  COMPILE_OPTIONS -Wno-c23-extensions)

set(fonts fonts/Inter-Regular.ttf fonts/LICENSE.txt)
set(tutorial_fonts ${fonts} fonts/Inter-SemiBold.ttf fonts/JetBrainsMonoNL-Regular.ttf fonts/LICENSE-JetBrainsMono.txt)

add_executable(tutorial main.cpp)
target_link_libraries(tutorial PRIVATE tutorial_scene plum)
plum_program(tutorial ID plum-tutorial ICON ${PROJECT_SOURCE_DIR}/logo/icon WEB_PAGE web/shell.html)
plum_add_assets(tutorial ${PROJECT_SOURCE_DIR}/assets FILES ${tutorial_fonts} images/plum.png)
plum_target_defaults(tutorial)
if(EMSCRIPTEN)
  target_link_options(tutorial PRIVATE --profiling-funcs)
  # The plum on the loading page and the browser's tab.
  configure_file(${PROJECT_SOURCE_DIR}/logo/icon/plum.svg plum.svg COPYONLY)
  configure_file(${PROJECT_SOURCE_DIR}/logo/small.svg plum-small.svg COPYONLY)
endif()

# The program of lesson 2, as the lesson shows it.
if(NOT EMSCRIPTEN)
  add_executable(tutorial_first_window lessons/02_first_window.cpp)
  target_link_libraries(tutorial_first_window PRIVATE plum)
  plum_add_assets(tutorial_first_window ${PROJECT_SOURCE_DIR}/assets FILES ${fonts})
  plum_target_defaults(tutorial_first_window)
endif()

# Run by hand: writes the lessons' code and pictures (see generate_tutorial_images.cpp).
if(TARGET plum_example_pictures)
  add_executable(tutorial_images generate_tutorial_images.cpp)
  target_link_libraries(tutorial_images PRIVATE tutorial_scene plum_example_pictures)
  target_compile_definitions(tutorial_images PRIVATE
    PLUM_LESSONS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/lessons"
    PLUM_TODO_DIR="${PROJECT_SOURCE_DIR}/examples/todo"
    PLUM_TASKS_DIR="${PROJECT_SOURCE_DIR}/examples/tasks")
  plum_target_defaults(tutorial_images)
endif()
