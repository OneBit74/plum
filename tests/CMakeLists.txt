include(GoogleTest)

add_executable(engine_tests
  application_test.cpp
  box_batcher_test.cpp
  ecs_smoke_test.cpp)
target_link_libraries(engine_tests PRIVATE engine_app engine_ecs engine_render_batching GTest::gtest_main GTest::gmock)
engine_target_defaults(engine_tests)

gtest_discover_tests(engine_tests)
