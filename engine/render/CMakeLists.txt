add_library(engine_render_api INTERFACE)
target_include_directories(engine_render_api INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(engine_render_api INTERFACE engine_platform_api)

# Backend-independent CPU code (sorting, batching, vertex generation); tests link this.
add_library(engine_render_batching STATIC src/box_batcher.cpp)
target_link_libraries(engine_render_batching PUBLIC engine_render_api)
engine_target_defaults(engine_render_batching)

# Shaders compile for every backend this platform supports and are embedded as headers.
set(ENGINE_SHADER_OUTPUT_DIR ${CMAKE_CURRENT_BINARY_DIR}/shaders)
bgfx_compile_shaders(
  TYPE VERTEX
  SHADERS shaders/vs_box.sc
  VARYING_DEF ${CMAKE_CURRENT_SOURCE_DIR}/shaders/varying.def.sc
  OUTPUT_DIR ${ENGINE_SHADER_OUTPUT_DIR}
  OUT_FILES_VAR ENGINE_VERTEX_SHADERS
  AS_HEADERS)
bgfx_compile_shaders(
  TYPE FRAGMENT
  SHADERS shaders/fs_box.sc
  VARYING_DEF ${CMAKE_CURRENT_SOURCE_DIR}/shaders/varying.def.sc
  OUTPUT_DIR ${ENGINE_SHADER_OUTPUT_DIR}
  OUT_FILES_VAR ENGINE_FRAGMENT_SHADERS
  AS_HEADERS)

# bgfx implementation of IRenderer.
add_library(engine_render STATIC src/bgfx_renderer.cpp ${ENGINE_VERTEX_SHADERS} ${ENGINE_FRAGMENT_SHADERS})
target_include_directories(engine_render PRIVATE ${ENGINE_SHADER_OUTPUT_DIR})
target_link_libraries(engine_render PUBLIC engine_render_api PRIVATE engine_render_batching bgfx::bgfx)
engine_target_defaults(engine_render)
