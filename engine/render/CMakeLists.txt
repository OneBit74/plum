add_library(engine_render_api INTERFACE)
target_include_directories(engine_render_api INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(engine_render_api INTERFACE engine_platform_api)

# bgfx implementation of IRenderer.
add_library(engine_render STATIC src/bgfx_renderer.cpp)
target_link_libraries(engine_render PUBLIC engine_render_api PRIVATE bgfx::bgfx)
engine_target_defaults(engine_render)
