# SPDX-License-Identifier: MPL-2.0
add_library(plum_render_api INTERFACE)
target_include_directories(plum_render_api INTERFACE $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(plum_render_api INTERFACE plum_platform_api plum_text plum_image)

# Image decoding (bimg, part of the bgfx package) and mipmaps; CPU only, unit-tested.
add_library(plum_image STATIC src/atlas_packer.cpp src/image_data.cpp)
target_include_directories(plum_image PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/internal>)  # for the renderer and tests; not installed
target_link_libraries(plum_image PUBLIC plum_core PRIVATE bgfx::bimg_decode bgfx::bimg bgfx::bx)
plum_target_defaults(plum_image)

# Backend-independent CPU code (sorting, batching, vertex generation); tests link this.
add_library(plum_render_batching STATIC src/draw_list.cpp src/damage.cpp src/path.cpp src/path_chain.cpp src/path_fill.cpp src/path_hit.cpp src/stroke.cpp)
target_include_directories(plum_render_batching PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/internal>)  # not installed
target_link_libraries(plum_render_batching PUBLIC plum_render_api)
plum_target_defaults(plum_render_batching)

# Shaders compile for every backend this platform supports and are embedded as headers.
set(PLUM_SHADER_OUTPUT_DIR ${CMAKE_CURRENT_BINARY_DIR}/shaders)
set(PLUM_SHADER_PROFILES)
if(WIN32)
  # Those for Direct3D 11 take Microsoft's compiler: they are in shaders/dxbc, made by
  # tools/d3d-shaders.sh.
  set(PLUM_SHADER_PROFILES PROFILES spirv 430 300_es)
endif()
bgfx_compile_shaders(
  TYPE VERTEX
  SHADERS shaders/vs_box.sc shaders/vs_text.sc shaders/vs_image.sc shaders/vs_curve.sc shaders/vs_material.sc
  VARYING_DEF ${CMAKE_CURRENT_SOURCE_DIR}/shaders/varying.def.sc
  OUTPUT_DIR ${PLUM_SHADER_OUTPUT_DIR}
  OUT_FILES_VAR PLUM_VERTEX_SHADERS
  ${PLUM_SHADER_PROFILES}
  AS_HEADERS)
bgfx_compile_shaders(
  TYPE FRAGMENT
  SHADERS shaders/fs_box.sc shaders/fs_text.sc shaders/fs_image.sc shaders/fs_curve.sc shaders/fs_present.sc
    shaders/fs_box_linear.sc shaders/fs_curve_linear.sc
  VARYING_DEF ${CMAKE_CURRENT_SOURCE_DIR}/shaders/varying.def.sc
  OUTPUT_DIR ${PLUM_SHADER_OUTPUT_DIR}
  OUT_FILES_VAR PLUM_FRAGMENT_SHADERS
  ${PLUM_SHADER_PROFILES}
  AS_HEADERS)

# bgfx implementation of IRenderer.
# Programs, layouts and submission shared by the renderer and the GPU tests.
add_library(plum_render_pipelines STATIC src/bgfx_quad_pipelines.cpp src/bgfx_image_atlas.cpp
  ${PLUM_VERTEX_SHADERS} ${PLUM_FRAGMENT_SHADERS})
target_include_directories(plum_render_pipelines
  PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>  # the GPU tests use its internals
  PRIVATE ${PLUM_SHADER_OUTPUT_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/shaders)  # shaders: dxbc/
# embedded_shader.h includes bx headers directly.
target_link_libraries(plum_render_pipelines PUBLIC plum_render_batching bgfx::bgfx bgfx::bx)
plum_target_defaults(plum_render_pipelines)

add_library(plum_render STATIC src/bgfx_renderer.cpp)
target_link_libraries(plum_render PUBLIC plum_render_api PRIVATE plum_render_pipelines)
plum_add_shaders(plum_render shaders/materials NAME plum_render_materials DXBC shaders/dxbc)  # the checkerboard of missing ones
plum_target_defaults(plum_render)
