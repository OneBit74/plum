# SPDX-License-Identifier: MPL-2.0
# Keeps the core of plum/ecs (scene, layout, input, focus, scrolling, text fields, themes,
# animation, bindings) free of what is built on it: widgets, templates, reflection,
# persistence, native windows, UiSystem. Fails when a core file includes a file that is not
# in the core, and when a file is in neither list below: say where a new one belongs.
#   cmake -DROOT=<repository> -P tests/check_ecs_layers.cmake
# Names without directory and extension; a name counts for its .hpp and .cpp.
set(core
  after_events animation ascii bindings clipping components double_click entity_tree_walk focus
  frames interaction layout layout_cache layout_store modal path_through scene scroll snap spawn
  stacking text_field theme themes ui_thread window_viewport)
set(above
  accessibility behaviors behaviors_detail clone clone_detail core_reflection describe in_page_windows
  native_window native_window_host persistence reflection template_file template_folder template_nodes
  template_types template_update template_writer templates templates_reflection ui undo value_json widget_kind widgets)

file(GLOB_RECURSE files RELATIVE ${ROOT}/plum/ecs ${ROOT}/plum/ecs/*.hpp ${ROOT}/plum/ecs/*.cpp)
set(names "")
foreach(file IN LISTS files)
  get_filename_component(name ${file} NAME_WE)
  if(NOT file MATCHES "^src/widgets/")
    list(APPEND names ${name})
  endif()
endforeach()
list(REMOVE_DUPLICATES names)

set(wrong "")
foreach(name IN LISTS core above)
  if(NOT name IN_LIST names)
    string(APPEND wrong "  ${name}: listed in tests/check_ecs_layers.cmake, but there is no such file\n")
  endif()
endforeach()
foreach(name IN LISTS names)
  if(NOT name IN_LIST core AND NOT name IN_LIST above)
    string(APPEND wrong "  ${name}: in neither list of tests/check_ecs_layers.cmake\n")
  endif()
endforeach()

set(checked 0)
foreach(file IN LISTS files)
  get_filename_component(name ${file} NAME_WE)
  if(file MATCHES "^src/widgets/" OR NOT name IN_LIST core)
    continue()
  endif()
  math(EXPR checked "${checked} + 1")
  file(STRINGS ${ROOT}/plum/ecs/${file} includes REGEX "^[ \t]*#[ \t]*include[ \t]*[\"<]")
  foreach(line IN LISTS includes)
    string(REGEX REPLACE "^[^\"<]*[\"<]([^\">]*)[\">].*$" "\\1" path "${line}")
    get_filename_component(included "${path}" NAME_WE)
    # Else another module or a library.
    if(path MATCHES "^plum/ecs/|widgets/|^[a-z_]+\\.hpp$" AND NOT included IN_LIST core)
      string(APPEND wrong "  plum/ecs/${file} is in the core and includes ${path}, which is not\n")
    endif()
  endforeach()
endforeach()
if(checked LESS 30)
  message(FATAL_ERROR "only ${checked} core files found in '${ROOT}/plum/ecs'")
endif()
if(wrong)
  message(FATAL_ERROR "the core of plum/ecs must not use what is built on it:\n${wrong}")
endif()
message(STATUS "${checked} core files of plum/ecs use only the core")
