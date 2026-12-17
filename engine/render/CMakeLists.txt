add_library(engine_render_api INTERFACE)
target_include_directories(engine_render_api INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(engine_render_api INTERFACE engine_platform_api engine_text engine_image)

# Image decoding (bimg, part of the bgfx package) and mipmaps; CPU only, unit-tested.
add_library(engine_image STATIC src/atlas_packer.cpp src/image_data.cpp)
target_include_directories(engine_image PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(engine_image PUBLIC engine_core PRIVATE bgfx::bimg_decode bgfx::bimg bgfx::bx)
engine_target_defaults(engine_image)

# Backend-independent CPU code (sorting, batching, vertex generation); tests link this.
add_library(engine_render_batching STATIC src/draw_list.cpp src/damage.cpp src/path.cpp src/path_chain.cpp src/path_fill.cpp src/stroke.cpp)
target_link_libraries(engine_render_batching PUBLIC engine_render_api)
engine_target_defaults(engine_render_batching)

# Shaders compile for every backend this platform supports and are embedded as headers.
set(ENGINE_SHADER_OUTPUT_DIR ${CMAKE_CURRENT_BINARY_DIR}/shaders)
bgfx_compile_shaders(
  TYPE VERTEX
  SHADERS shaders/vs_box.sc shaders/vs_text.sc shaders/vs_image.sc shaders/vs_curve.sc
  VARYING_DEF ${CMAKE_CURRENT_SOURCE_DIR}/shaders/varying.def.sc
  OUTPUT_DIR ${ENGINE_SHADER_OUTPUT_DIR}
  OUT_FILES_VAR ENGINE_VERTEX_SHADERS
  AS_HEADERS)
bgfx_compile_shaders(
  TYPE FRAGMENT
  SHADERS shaders/fs_box.sc shaders/fs_text.sc shaders/fs_image.sc shaders/fs_curve.sc
  VARYING_DEF ${CMAKE_CURRENT_SOURCE_DIR}/shaders/varying.def.sc
  OUTPUT_DIR ${ENGINE_SHADER_OUTPUT_DIR}
  OUT_FILES_VAR ENGINE_FRAGMENT_SHADERS
  AS_HEADERS)

# bgfx implementation of IRenderer.
# Programs, layouts and submission shared by the renderer and the GPU tests.
add_library(engine_render_pipelines STATIC src/bgfx_quad_pipelines.cpp src/bgfx_image_atlas.cpp
  ${ENGINE_VERTEX_SHADERS} ${ENGINE_FRAGMENT_SHADERS})
target_include_directories(engine_render_pipelines
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src
  PRIVATE ${ENGINE_SHADER_OUTPUT_DIR})
# embedded_shader.h includes bx headers directly.
target_link_libraries(engine_render_pipelines PUBLIC engine_render_batching bgfx::bgfx bgfx::bx)
engine_target_defaults(engine_render_pipelines)

add_library(engine_render STATIC src/bgfx_renderer.cpp)
target_link_libraries(engine_render PUBLIC engine_render_api PRIVATE engine_render_pipelines)
engine_target_defaults(engine_render)
