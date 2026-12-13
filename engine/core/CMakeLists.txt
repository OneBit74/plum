add_library(engine_core INTERFACE)
target_include_directories(engine_core INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(engine_core INTERFACE cxx_std_26)
target_link_libraries(engine_core INTERFACE glm::glm Fruit::fruit)

if(ENGINE_ENABLE_PROFILING)
  target_compile_definitions(engine_core INTERFACE ENGINE_PROFILING)
  target_link_libraries(engine_core INTERFACE Tracy::TracyClient)
endif()

if(EMSCRIPTEN)
  # Emscripten's default stack is 64 KiB; the recursive scene passes, image decoding and
  # large composition roots overflowed it (heap corruption, not a clean error, in release
  # builds). Every program linking the engine gets 1 MiB.
  target_link_options(engine_core INTERFACE -sSTACK_SIZE=1MB)
endif()
