# SPDX-License-Identifier: MPL-2.0
# Asset services (Fruit components) on top of the render API. No GPU code here: tests use
# a mock renderer.
add_library(plum_assets STATIC src/font_cache.cpp src/image_cache.cpp src/image_loader.cpp src/library_assets.cpp src/program_directory.cpp)
target_include_directories(plum_assets PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(plum_assets PUBLIC plum_core plum_render_api)
plum_target_defaults(plum_assets)
