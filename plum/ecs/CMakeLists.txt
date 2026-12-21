# Scene components and the bridge from the ECS to IRenderer. The renderer does not know
# about the ECS; this module only uses the render API.
add_library(plum_ecs STATIC src/accessibility.cpp src/after_events.cpp src/animation.cpp src/bindings.cpp src/ui_thread.cpp src/focus.cpp src/frames.cpp src/interaction.cpp src/layout.cpp src/layout_cache.cpp src/modal.cpp src/native_window.cpp src/path_through.cpp src/persistence.cpp src/reflection.cpp src/scene.cpp src/scroll.cpp src/snap.cpp src/text_field.cpp src/theme.cpp src/ui.cpp src/widgets/widget_parts.cpp src/widgets/popup.cpp src/widgets/reorder_resize.cpp src/widgets/slider.cpp src/widgets/tooltip.cpp src/widgets/tabs.cpp src/widgets/number_field.cpp src/widgets/progress_bar.cpp src/widgets/dropdown.cpp src/widgets/color_picker.cpp src/widgets/context_menu.cpp src/widgets/choices.cpp src/widgets/building_blocks.cpp src/widgets/widgets.cpp)
target_include_directories(plum_ecs PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(plum_ecs PUBLIC plum_core plum_settings plum_accessibility_api plum_platform_api plum_render_api plum_assets ${PLUM_FLECS_TARGET})
plum_target_defaults(plum_ecs)
