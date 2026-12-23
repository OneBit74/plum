# SPDX-License-Identifier: MPL-2.0
# Keeps plum/ecs in layers, so that it can be split into targets later: each file includes
# only files of its own layer and of those under it.
#   core       scene, layout, input, focus, scrolling, text fields, themes, animation, bindings
#   services   on the core: reflection, persistence, accessibility, copies, undo. What widgets
#              and templates add to them is registered in the world (internal/describe.hpp,
#              access_kinds.hpp, persist_kinds.hpp)
#   widgets, templates   on the services; neither knows the other
#   (top)      UiSystem and what puts everything together: may include all
# Fails when a file includes one it may not, and when a file is in none of the lists below:
# say where a new one belongs.
#   cmake -DROOT=<repository> -P tests/check_ecs_layers.cmake
# Names without directory and extension; a name counts for its .hpp and .cpp. All of
# src/widgets/ is in the layer "widgets".
set(core
  after_events animation ascii bindings clipping components double_click entity_tree_walk focus focus_search
  frames interaction key_fallbacks layout layout_cache layout_store modal path_through scene scroll snap spawn
  stacking text_field theme themes ui_thread window_viewport)
set(services
  access_kinds access_text accessibility clone clone_detail core_reflection describe native_window persist_kinds
  persistence reflection ui_texture undo value_json widget_kind)
set(widgets widgets list_view selection table_view)
set(templates
  behaviors behaviors_detail template_apply template_file template_folder template_merge template_nodes template_source template_types
  template_update template_writer templates templates_detail
  templates_reflection)
set(top areas in_page_windows native_window_host surface_scope ui ui_texture_host)

set(core_uses core)
set(services_uses core services)
set(widgets_uses core services widgets)
set(templates_uses core services templates)
set(layers core services widgets templates top)

file(GLOB_RECURSE files RELATIVE ${ROOT}/plum/ecs ${ROOT}/plum/ecs/*.hpp ${ROOT}/plum/ecs/*.cpp)
set(names "")
foreach(file IN LISTS files)
  get_filename_component(name ${file} NAME_WE)
  if(file MATCHES "^src/widgets/")
    list(APPEND widgets ${name})
  endif()
  list(APPEND names ${name})
endforeach()
list(REMOVE_DUPLICATES names)
list(REMOVE_DUPLICATES widgets)

set(wrong "")
foreach(layer IN LISTS layers)
  foreach(name IN LISTS ${layer})
    if(NOT name IN_LIST names)
      string(APPEND wrong "  ${name}: listed in tests/check_ecs_layers.cmake, but there is no such file\n")
    endif()
    if(DEFINED layer_of_${name})
      string(APPEND wrong "  ${name}: in two layers, ${layer_of_${name}} and ${layer}\n")
    endif()
    set(layer_of_${name} ${layer})
  endforeach()
endforeach()
foreach(name IN LISTS names)
  if(NOT DEFINED layer_of_${name})
    string(APPEND wrong "  ${name}: in no list of tests/check_ecs_layers.cmake\n")
  endif()
endforeach()

set(checked 0)
foreach(file IN LISTS files)
  get_filename_component(name ${file} NAME_WE)
  set(layer "${layer_of_${name}}")
  if(NOT DEFINED ${layer}_uses)
    continue()  # the top, or no layer (reported above)
  endif()
  math(EXPR checked "${checked} + 1")
  file(STRINGS ${ROOT}/plum/ecs/${file} includes REGEX "^[ \t]*#[ \t]*include[ \t]*[\"<]")
  foreach(line IN LISTS includes)
    string(REGEX REPLACE "^[^\"<]*[\"<]([^\">]*)[\">].*$" "\\1" path "${line}")
    get_filename_component(included "${path}" NAME_WE)
    # Else another module or a library.
    if(path MATCHES "^plum/ecs/|widgets/|^(\\.\\./)?[a-z_]+\\.hpp$" AND NOT "${layer_of_${included}}" IN_LIST ${layer}_uses)
      string(APPEND wrong "  plum/ecs/${file} is in the layer ${layer} and includes ${path}, which is in none it may use\n")
    endif()
  endforeach()
endforeach()
if(checked LESS 90)
  message(FATAL_ERROR "only ${checked} files with a layer found in '${ROOT}/plum/ecs'")
endif()
if(wrong)
  message(FATAL_ERROR "plum/ecs is not in its layers:\n${wrong}")
endif()
message(STATUS "${checked} files of plum/ecs use only the layers they may")
