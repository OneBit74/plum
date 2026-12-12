add_library(engine_core INTERFACE)
target_include_directories(engine_core INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(engine_core INTERFACE cxx_std_26)
target_link_libraries(engine_core INTERFACE glm::glm PkgConfig::fruit)

if(ENGINE_ENABLE_PROFILING)
  target_compile_definitions(engine_core INTERFACE ENGINE_PROFILING)
  target_link_libraries(engine_core INTERFACE Tracy::TracyClient)
endif()
