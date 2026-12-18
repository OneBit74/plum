include(GoogleTest)

add_executable(engine_tests
  accessibility_test.cpp
  animation_test.cpp
  bindings_test.cpp
  application_test.cpp
  atlas_test.cpp
  docs_examples_test.cpp
  drag_test.cpp
  damage_test.cpp
  draw_list_test.cpp
  ecs_smoke_test.cpp
  guide_examples_test.cpp
  focus_test.cpp
  ${PROJECT_SOURCE_DIR}/engine/platform/src/glfw_keys.cpp
  font_assets_test.cpp
  font_cache_test.cpp
  font_face_test.cpp
  image_cache_test.cpp
  image_data_test.cpp
  interaction_test.cpp
  layout_test.cpp
  scene_test.cpp
  scroll_test.cpp
  settings_test.cpp
  slot_map_test.cpp
  snap_test.cpp
  stacking_test.cpp
  widgets_test.cpp
  slug_font_data_test.cpp
  text_editor_test.cpp
  text_field_test.cpp
  text_layout_test.cpp
  modal_test.cpp
  monitor_test.cpp
  more_widgets_test.cpp
  native_window_test.cpp
  path_test.cpp
  path_fill_test.cpp
  path_chain_test.cpp
  path_through_test.cpp
  persistence_test.cpp
  stroke_test.cpp
  context_menu_test.cpp
  tooltip_test.cpp
  layout_verify_test.cpp
  ui_test.cpp)
target_link_libraries(engine_tests PRIVATE engine_app engine_ecs engine_settings engine_render_batching engine_text engine_assets GTest::gtest_main GTest::gmock)
engine_target_defaults(engine_tests)
target_compile_definitions(engine_tests PRIVATE ENGINE_TEST_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets")
# The guide's example pictures: their code and the guide must agree (guide_examples_test.cpp).
target_link_libraries(engine_tests PRIVATE engine_guide_examples)
target_compile_definitions(engine_tests PRIVATE
  ENGINE_GUIDE_PATH="${PROJECT_SOURCE_DIR}/docs/GUIDE.md"
  ENGINE_GUIDE_EXAMPLES_SOURCE="${PROJECT_SOURCE_DIR}/docs/examples/guide_examples.cpp")
# The GLFW key mapping is tested directly; it only needs GLFW's constants.
target_include_directories(engine_tests PRIVATE ${PROJECT_SOURCE_DIR}/engine/platform/src)
target_link_libraries(engine_tests PRIVATE glfw)

# Every reused layout is checked against a fresh one (layout_verify_test.cpp fails the run
# when one was stale).
gtest_discover_tests(engine_tests PROPERTIES ENVIRONMENT ENGINE_VERIFY_LAYOUT=1)

# GPU tests render offscreen through the real bgfx pipeline and compare against the CPU
# reference. They need a GPU and an X display, so they are opt-in (the debug preset
# enables them; nix builds do not) and labelled "gpu".
if(ENGINE_BUILD_GPU_TESTS)
  add_executable(engine_gpu_tests gpu/text_render_test.cpp ${PROJECT_SOURCE_DIR}/engine/platform/src/glfw_native.cpp)
  target_include_directories(engine_gpu_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/engine/platform/src)
  target_link_libraries(engine_gpu_tests PRIVATE engine_render_pipelines engine_text engine_image
    engine_platform_api glfw GTest::gtest_main)
  target_compile_definitions(engine_gpu_tests PRIVATE ENGINE_TEST_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets")
  engine_target_defaults(engine_gpu_tests)
  # Windowed tests never run at the same time (RESOURCE_LOCK window): on macOS, glfwInit in
  # two processes starting together sometimes never returns (AppKit's launch never
  # completes in one of them; seen about 1 in 6 times with two in parallel, never alone).
  foreach(backend IN LISTS ENGINE_GPU_TEST_BACKENDS)
    add_test(NAME gpu_text_render_${backend} COMMAND engine_gpu_tests)
    set_tests_properties(gpu_text_render_${backend} PROPERTIES
      LABELS gpu ENVIRONMENT ENGINE_BGFX_RENDERER=${backend} TIMEOUT 120
      RESOURCE_LOCK window)
  endforeach()

  # Partial redraws through the real renderer (its own process: it starts bgfx itself).
  add_executable(engine_gpu_renderer_tests gpu/partial_redraw_test.cpp gpu/window_system_test.cpp gpu/path_render_test.cpp)
  target_include_directories(engine_gpu_renderer_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(engine_gpu_renderer_tests PRIVATE engine_platform engine_render engine_render_batching engine_text
    GTest::gtest_main)
  target_compile_definitions(engine_gpu_renderer_tests PRIVATE ENGINE_TEST_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets")
  engine_target_defaults(engine_gpu_renderer_tests)
  foreach(backend IN LISTS ENGINE_GPU_TEST_BACKENDS)
    add_test(NAME gpu_partial_redraw_${backend} COMMAND engine_gpu_renderer_tests)
    set_tests_properties(gpu_partial_redraw_${backend} PROPERTIES
      LABELS gpu ENVIRONMENT ENGINE_BGFX_RENDERER=${backend} TIMEOUT 120
      RESOURCE_LOCK window)
  endforeach()
endif()
