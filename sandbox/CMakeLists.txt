# SPDX-License-Identifier: MIT-0
# Everything on the screen, without a window or a GPU: tests/sandbox_test.cpp runs it too.
add_library(sandbox_scene STATIC
  scene.cpp common.cpp background.cpp layout_panel.cpp scroll_list.cpp accent_picker.cpp settings.cpp
  widgets_window.cpp files_window.cpp screen_window.cpp keys_window.cpp gallery.cpp menu_bar.cpp inspector_reporter.cpp)
target_include_directories(sandbox_scene PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(sandbox_scene PUBLIC plum_accessibility_api plum_assets plum_dev plum_ecs plum_settings
  My::widgets)  # a widget from a library: widget-template/
# templates/*.plum, defined and followed by scene.cpp. *.parchment.plum: versions of others for
# the theme "Parchment" (a template group).
plum_add_templates(sandbox_scene templates NAME sandbox_templates)
# shaders/*.sc, the materials of the Gallery's last page.
plum_add_shaders(sandbox_scene shaders NAME sandbox_shaders)
plum_target_defaults(sandbox_scene)

add_executable(sandbox main.cpp)
target_link_libraries(sandbox PRIVATE sandbox_scene plum_accessibility plum_app plum_assets plum_dev plum_ecs plum_platform plum_render plum_profile_memory)
plum_program(sandbox ID plum-sandbox ICON ${PROJECT_SOURCE_DIR}/logo/icon)  # PLUM's logo, see logo/LICENSE.md
plum_add_assets(sandbox ${PROJECT_SOURCE_DIR}/assets)
plum_target_defaults(sandbox)
if(EMSCRIPTEN)
  set_target_properties(sandbox PROPERTIES SUFFIX ".html")
  target_link_options(sandbox PRIVATE
    -sALLOW_MEMORY_GROWTH=1
    -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2
    # Function names in stack traces, and stacks for uncaught errors in the console.
    --profiling-funcs
    "--pre-js=${CMAKE_CURRENT_SOURCE_DIR}/web/pre.js"
    # A bare page: just the canvas (Emscripten's default page locks the pointer on click).
    "--shell-file=${CMAKE_CURRENT_SOURCE_DIR}/web/shell.html")
  set_target_properties(sandbox PROPERTIES
    LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/web/pre.js;${CMAKE_CURRENT_SOURCE_DIR}/web/shell.html")
endif()
plum_package(sandbox TITLE "PLUM sandbox" CATEGORIES Development
  DESCRIPTION "The sandbox of the PLUM UI engine: every widget and feature, to try by hand"
  MAINTAINER "PLUM <noreply@invalid>"
  EXTRA_COMPONENTS plum-sdk)
