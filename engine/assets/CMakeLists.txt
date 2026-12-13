# Asset services (Fruit components) on top of the render API. No GPU code here: tests use
# a mock renderer.
add_library(engine_assets STATIC src/font_cache.cpp src/image_cache.cpp)
target_include_directories(engine_assets PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(engine_assets PUBLIC engine_core engine_render_api)
engine_target_defaults(engine_assets)
