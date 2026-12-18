add_executable(calculator main.cpp)
target_link_libraries(calculator PRIVATE plum_app plum_assets plum_ecs plum_platform plum_render)
# The font is read from the source tree (the browser: preloaded at /assets).
if(EMSCRIPTEN)
  target_compile_definitions(calculator PRIVATE CALCULATOR_ASSETS_DIR="/assets")
  set_target_properties(calculator PROPERTIES SUFFIX ".html")
  target_link_options(calculator PRIVATE -sALLOW_MEMORY_GROWTH=1 -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2
    "--preload-file=${PROJECT_SOURCE_DIR}/assets/fonts/Inter-Regular.ttf@/assets/fonts/Inter-Regular.ttf"
    "--shell-file=${PROJECT_SOURCE_DIR}/sandbox/web/shell.html")
else()
  target_compile_definitions(calculator PRIVATE CALCULATOR_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets")
endif()
plum_target_defaults(calculator)
