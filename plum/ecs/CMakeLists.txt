# SPDX-License-Identifier: MPL-2.0
# Scene components and the bridge from the ECS to IRenderer. The renderer does not know
# about the ECS; this module only uses the render API.
#
# Three libraries, and plum_ecs for all of them. A program links what it needs:
#   plum_ui_core    layout, input, focus, scrolling, text fields, themes, animation, bindings,
#                   reflection, persistence, accessibility, windows and UiSystem
#   plum_widgets    on the core: controls, tabs, lists, tables, trees, menus, docking
#   plum_templates  on the core: templates, their files and behaviors
# Neither of the last two needs the other, and the core refers to nothing in them (linkers
# that go through the libraries once need that; tests/check_ecs_layers.cmake keeps it so).
# How UiSystem gets to know what is linked: include/plum/ecs/linked.hpp.
add_library(plum_ui_core STATIC
  src/access_text.cpp
  src/accessibility.cpp
  src/after_events.cpp
  src/animation.cpp
  src/bindings.cpp
  src/clone.cpp
  src/core_reflection.cpp
  src/focus.cpp
  src/focus_search.cpp
  src/frames.cpp
  src/given_by_widget.cpp
  src/interaction.cpp
  src/keep_in_view.cpp
  src/layout.cpp
  src/layout_cache.cpp
  src/layout_transition.cpp
  src/linked.cpp
  src/links.cpp
  src/modal.cpp
  src/native_window.cpp
  src/native_window_host.cpp
  src/path_through.cpp
  src/persistence.cpp
  src/reflection.cpp
  src/scene.cpp
  src/scroll.cpp
  src/snap.cpp
  src/text_field.cpp
  src/theme.cpp
  src/themes.cpp
  src/touch.cpp
  src/ui.cpp
  src/ui_texture.cpp
  src/ui_texture_host.cpp
  src/ui_thread.cpp
  src/undo.cpp
  src/value_json.cpp
  src/window_viewport.cpp)
target_link_libraries(plum_ui_core PUBLIC plum_core plum_settings plum_accessibility_api plum_platform_api plum_render_api plum_assets ${PLUM_FLECS_TARGET}
  PRIVATE plum_render_batching)  # paths: their bounds and places along them (no GPU)

add_library(plum_widgets STATIC
  src/in_page_windows.cpp
  src/widgets/building_blocks.cpp
  src/widgets/choices.cpp
  src/widgets/color_picker.cpp
  src/widgets/context_menu.cpp
  src/widgets/dock_space.cpp
  src/widgets/dropdown.cpp
  src/widgets/item_keys.cpp
  src/widgets/list_rows.cpp
  src/widgets/list_view.cpp
  src/widgets/menu_bar.cpp
  src/widgets/number_field.cpp
  src/widgets/popup.cpp
  src/widgets/progress_bar.cpp
  src/widgets/reorder_resize.cpp
  src/widgets/row_offsets.cpp
  src/widgets/selection.cpp
  src/widgets/slider.cpp
  src/widgets/split_pane.cpp
  src/widgets/table_cells.cpp
  src/widgets/table_editing.cpp
  src/widgets/table_columns.cpp
  src/widgets/table_view.cpp
  src/widgets/tabs.cpp
  src/widgets/tooltip.cpp
  src/widgets/tree_view.cpp
  src/widgets/varied_rows.cpp
  src/widgets/virtual_rows.cpp
  src/widgets/widget_parts.cpp
  src/widgets/widget_steps.cpp
  src/widgets/widgets.cpp
  src/widgets/widgets_accessibility.cpp
  src/widgets/widgets_persistence.cpp
  src/widgets/widgets_reflection.cpp)
target_link_libraries(plum_widgets PUBLIC plum_ui_core)

add_library(plum_templates STATIC
  src/behaviors.cpp
  src/template_apply.cpp
  src/template_file.cpp
  src/template_folder.cpp
  src/template_groups.cpp
  src/template_merge.cpp
  src/template_steps.cpp
  src/template_update.cpp
  src/template_writer.cpp
  src/templates.cpp
  src/templates_reflection.cpp)
target_link_libraries(plum_templates PUBLIC plum_ui_core)

# Object files on the link line of each program that links the library, also through another
# library that links it privately: they tell the core what is there. TARGET_NAME: so that the
# installed package names Plum::widgets_linked.
add_library(plum_widgets_linked OBJECT src/widgets/widgets_linked.cpp)
add_library(plum_templates_linked OBJECT src/templates_linked.cpp)
foreach(library plum_widgets plum_templates)
  target_link_libraries(${library}_linked PRIVATE plum_ui_core)
  target_link_libraries(${library} INTERFACE $<TARGET_OBJECTS:$<TARGET_NAME:${library}_linked>>)
endforeach()

foreach(target plum_ui_core plum_widgets plum_templates plum_widgets_linked plum_templates_linked)
  target_include_directories(${target} PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
  # Helpers shared with plum_dev and the tests; not installed.
  target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/internal)
  plum_target_defaults(${target})
endforeach()

add_library(plum_ecs INTERFACE)
target_link_libraries(plum_ecs INTERFACE plum_widgets plum_templates plum_ui_core)
