# SPDX-License-Identifier: MPL-2.0
# Depends only on the module interfaces, so tests can run it with mocks and no GPU or window.
add_library(plum_app STATIC src/application.cpp)
target_include_directories(plum_app PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(plum_app PUBLIC plum_core plum_platform_api plum_render_api)
plum_target_defaults(plum_app)
