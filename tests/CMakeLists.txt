include(GoogleTest)

add_executable(engine_tests
  application_test.cpp
  box_batcher_test.cpp
  ecs_smoke_test.cpp
  font_face_test.cpp
  slug_font_data_test.cpp)
target_link_libraries(engine_tests PRIVATE engine_app engine_ecs engine_render_batching engine_text GTest::gtest_main GTest::gmock)
engine_target_defaults(engine_tests)
target_compile_definitions(engine_tests PRIVATE ENGINE_TEST_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets")

gtest_discover_tests(engine_tests)
