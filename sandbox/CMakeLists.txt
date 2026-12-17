# Where the sandbox finds fonts at runtime. Dev builds read the source tree; packaged
# builds (see flake.nix) point it at the installed copy.
if(EMSCRIPTEN)
  # Assets are preloaded into the browser's in-memory filesystem at /assets.
  set(ENGINE_SANDBOX_ASSETS_DIR "/assets" CACHE PATH "Assets directory used by the sandbox")
else()
  set(ENGINE_SANDBOX_ASSETS_DIR "${PROJECT_SOURCE_DIR}/assets" CACHE PATH "Assets directory used by the sandbox")
endif()

add_executable(sandbox
  main.cpp common.cpp background.cpp layout_panel.cpp scroll_list.cpp accent_picker.cpp settings.cpp
  widgets_window.cpp gallery.cpp)
target_link_libraries(sandbox PRIVATE engine_accessibility engine_app engine_assets engine_ecs engine_platform engine_render engine_profile_memory)
target_compile_definitions(sandbox PRIVATE ENGINE_SANDBOX_ASSETS_DIR="${ENGINE_SANDBOX_ASSETS_DIR}")
engine_target_defaults(sandbox)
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
install(TARGETS sandbox RUNTIME DESTINATION bin)
install(DIRECTORY ${PROJECT_SOURCE_DIR}/assets/ DESTINATION share/engine/assets)
