# SPDX-License-Identifier: MIT-0
# Where the sandbox finds fonts at runtime. Dev builds read the source tree; packaged
# builds (see flake.nix) point it at the installed copy. Windows and portable Linux programs run on another
# machine than they were built on: their assets are next to them.
if(EMSCRIPTEN)
  # Assets are preloaded into the browser's in-memory filesystem at /assets.
  set(PLUM_SANDBOX_ASSETS_DIR "/assets" CACHE PATH "Assets directory used by the sandbox")
elseif(WIN32 OR PLUM_LINUX_PORTABLE)
  set(PLUM_SANDBOX_ASSETS_DIR "assets" CACHE STRING "Assets directory used by the sandbox")
else()
  set(PLUM_SANDBOX_ASSETS_DIR "${PROJECT_SOURCE_DIR}/assets" CACHE PATH "Assets directory used by the sandbox")
endif()

# Everything on the screen, without a window or a GPU: tests/sandbox_test.cpp runs it too.
add_library(sandbox_scene STATIC
  scene.cpp common.cpp background.cpp layout_panel.cpp scroll_list.cpp accent_picker.cpp settings.cpp
  widgets_window.cpp gallery.cpp inspector_reporter.cpp)
target_include_directories(sandbox_scene PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(sandbox_scene PUBLIC plum_accessibility_api plum_assets plum_dev plum_ecs plum_settings)
# templates/*.plum, defined and followed by scene.cpp.
plum_add_templates(sandbox_scene templates NAME sandbox_templates)
plum_target_defaults(sandbox_scene)

add_executable(sandbox main.cpp)
target_link_libraries(sandbox PRIVATE sandbox_scene plum_accessibility plum_app plum_assets plum_dev plum_ecs plum_platform plum_render plum_profile_memory)
target_compile_definitions(sandbox PRIVATE PLUM_SANDBOX_ASSETS_DIR="${PLUM_SANDBOX_ASSETS_DIR}")
plum_target_defaults(sandbox)
if(EMSCRIPTEN)
  set_target_properties(sandbox PROPERTIES SUFFIX ".html")
  target_link_options(sandbox PRIVATE
    -sALLOW_MEMORY_GROWTH=1
    -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2
    "--preload-file=${PROJECT_SOURCE_DIR}/assets@/assets"
    # Function names in stack traces, and stacks for uncaught errors in the console.
    --profiling-funcs
    "--pre-js=${CMAKE_CURRENT_SOURCE_DIR}/web/pre.js"
    # A bare page: just the canvas (Emscripten's default page locks the pointer on click).
    "--shell-file=${CMAKE_CURRENT_SOURCE_DIR}/web/shell.html")
  set_target_properties(sandbox PROPERTIES
    LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/web/pre.js;${CMAKE_CURRENT_SOURCE_DIR}/web/shell.html")
endif()
if(PLUM_LINUX_PORTABLE)
  # Program and assets in a directory of their own, a link in bin/: works unpacked anywhere
  # and as a .deb in /usr (programDirectory() follows the link). See PlumPackages.cmake.
  plum_copy_assets(sandbox "${PROJECT_SOURCE_DIR}/assets")
  file(CREATE_LINK ../lib/plum-sandbox/sandbox ${CMAKE_CURRENT_BINARY_DIR}/plum-sandbox SYMBOLIC)
  install(TARGETS sandbox RUNTIME DESTINATION lib/plum-sandbox COMPONENT sandbox)
  install(DIRECTORY ${PROJECT_SOURCE_DIR}/assets/ DESTINATION lib/plum-sandbox/assets COMPONENT sandbox)
  install(FILES ${CMAKE_CURRENT_BINARY_DIR}/plum-sandbox DESTINATION bin COMPONENT sandbox)
  return()
endif()
install(TARGETS sandbox RUNTIME DESTINATION bin)
if(WIN32)
  plum_copy_assets(sandbox "${PROJECT_SOURCE_DIR}/assets")
  install(DIRECTORY ${PROJECT_SOURCE_DIR}/assets/ DESTINATION bin/assets)
else()
  install(DIRECTORY ${PROJECT_SOURCE_DIR}/assets/ DESTINATION share/plum/assets)
endif()
