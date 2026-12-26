# SPDX-License-Identifier: MPL-2.0
# For the tests of programs and widget libraries: a renderer without a GPU and a UI that a test
# drives. Not part of Plum::plum; tests link Plum::testing. What else of PLUM a UI is made of
# (widgets, templates) the test links itself, or gets with what it tests.
add_library(plum_testing STATIC src/test_renderer.cpp src/ui_test.cpp)
target_include_directories(plum_testing PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(plum_testing PUBLIC plum_accessibility_api plum_assets plum_render_api plum_ui_core)
plum_target_defaults(plum_testing)
