# SPDX-License-Identifier: MPL-2.0
# Keeps plum/ecs in layers: each file includes only files of its own layer and of those under
# it, and is in the CMake target of its layer, so a program can link plum_ui_core without the
# widgets and templates.
#   core       scene, layout, input, focus, scrolling, text fields, themes, animation, bindings
#   services   on the core: reflection, persistence, accessibility, copies, undo. What widgets
#              and templates add to them is registered in the world (internal/describe.hpp,
#              access_kinds.hpp, persist_kinds.hpp)
#   frame      UiSystem and what it keeps of windows and textures; with the two above the
#              target plum_ui_core. It calls the widgets and templates through the tables of
#              internal/ui_steps.hpp
#   widgets, templates   on the services; neither knows the other. plum_widgets, plum_templates
# Fails when a file includes one it may not, is missing in its target or listed in another, and
# when it is in none of the lists below: say where a new one belongs.
#   cmake -DROOT=<repository> -P tests/check_ecs_layers.cmake
# Names without directory and extension; a name counts for its .hpp and .cpp. All of
# src/widgets/ is in the layer "widgets".
set(core
  advanced after_events animation animation_clock ascii bindings child_order clipping components double_click entity_tree_walk focus focus_search
  frames given_by_widget interaction keep_in_view key_fallbacks layout layout_cache layout_store layout_transition linked links modal path_through pointer_shape scene scroll scroll_parts snap spawn
  stacking text_field text_field_parts text_spans theme themes touch ui_steps ui_thread window_viewport)
set(services
  access_kinds access_text accessibility clone clone_detail core_reflection describe native_window persist_kinds
  persistence reflection ui_texture undo value_json widget_kind)
set(widgets widgets in_page_windows list_view mixed_number selection table_view)
set(templates
  behaviors behaviors_detail template_apply template_file template_folder template_groups template_merge template_nodes template_places template_source template_types template_versions
  template_update template_writer templates templates_detail
  template_steps templates_linked templates_reflection)
set(frame native_window_host surface_scope ui ui_texture_host)

set(core_uses core)
set(services_uses core services)
set(frame_uses core services frame)
set(widgets_uses core services widgets)
set(templates_uses core services templates)
set(layers core services frame widgets templates)

set(target_of_core plum_ui_core)
set(target_of_services plum_ui_core)
set(target_of_frame plum_ui_core)
set(target_of_widgets plum_widgets)
set(target_of_templates plum_templates)
set(targets plum_ui_core plum_widgets plum_templates)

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

# The targets: what plum/ecs/CMakeLists.txt compiles into each, and what each links.
file(READ ${ROOT}/plum/ecs/CMakeLists.txt cmake_lists)
string(REGEX REPLACE "#[^\n]*" "" cmake_lists "${cmake_lists}")
foreach(target IN LISTS targets)
  if(NOT cmake_lists MATCHES "add_library\\(${target} STATIC([^)]*)\\)")
    message(FATAL_ERROR "plum/ecs/CMakeLists.txt has no add_library(${target} STATIC ...)")
  endif()
  string(REGEX MATCHALL "[^ \t\r\n]+" sources "${CMAKE_MATCH_1}")
  if(cmake_lists MATCHES "add_library\\(${target}_linked OBJECT ([^)]*)\\)")
    list(APPEND sources ${CMAKE_MATCH_1})  # the object file it brings (linked.hpp)
  endif()
  foreach(source IN LISTS sources)
    get_filename_component(name ${source} NAME_WE)
    set(layer "${layer_of_${name}}")
    if(DEFINED target_of_${layer} AND NOT target_of_${layer} STREQUAL target)
      string(APPEND wrong "  plum/ecs/${source} is compiled into ${target}, but its layer ${layer} belongs to ${target_of_${layer}}\n")
    endif()
    list(APPEND compiled ${source})
  endforeach()
  string(REGEX MATCHALL "target_link_libraries\\(${target} [^)]*\\)" links "${cmake_lists}")
  foreach(other IN LISTS targets ITEMS plum_ecs)
    if(NOT other STREQUAL target AND NOT other STREQUAL "plum_ui_core" AND links MATCHES "[ ;]${other}[ ;)]")
      string(APPEND wrong "  ${target} links ${other}\n")
    endif()
  endforeach()
endforeach()
foreach(file IN LISTS files)
  if(file MATCHES "\\.cpp$" AND NOT file IN_LIST compiled)
    string(APPEND wrong "  plum/ecs/${file} is in no target of plum/ecs/CMakeLists.txt\n")
  endif()
endforeach()

set(checked 0)
foreach(file IN LISTS files)
  get_filename_component(name ${file} NAME_WE)
  set(layer "${layer_of_${name}}")
  if(NOT DEFINED ${layer}_uses)
    continue()  # no layer (reported above)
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
