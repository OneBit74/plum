# SPDX-License-Identifier: MPL-2.0
# Dev mode and the Inspector (docs/design/dev-mode-and-templates.md). With PLUM_DEV_TOOLS a
# library; without, only the header remains, whose functions are empty inline stubs, so
# applications build unchanged and link nothing of it.
if(PLUM_DEV_TOOLS)
  add_library(plum_dev STATIC src/app_selection.cpp src/asset_browser.cpp src/asset_drag.cpp src/asset_files.cpp src/behavior_parts.cpp src/dev_mode.cpp src/detail_panel.cpp src/entities_panel.cpp src/entity_tree.cpp src/field_access.cpp src/field_editors.cpp src/field_overrides.cpp src/history_buttons.cpp src/file_watcher.cpp src/select_mode.cpp src/selection_trail.cpp src/handles.cpp src/inspector_state.cpp src/panel_parts.cpp src/pinned_panels.cpp src/render_view.cpp src/template_files.cpp src/template_panel.cpp src/template_saving.cpp src/template_preview.cpp src/template_uses.cpp src/template_uses_panel.cpp src/theme_panel.cpp src/tree_commands.cpp src/tree_edit.cpp src/view_interaction.cpp)
  target_include_directories(plum_dev PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
  # The ECS module's internal helpers.
  target_include_directories(plum_dev PRIVATE ${PROJECT_SOURCE_DIR}/plum/ecs/internal)
  target_link_libraries(plum_dev PUBLIC plum_ecs)
  plum_target_defaults(plum_dev)
else()
  add_library(plum_dev INTERFACE)
  target_include_directories(plum_dev INTERFACE $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
  target_link_libraries(plum_dev INTERFACE plum_ecs)
endif()
