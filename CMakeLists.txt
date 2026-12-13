cmake_minimum_required(VERSION 3.28)
project(Engine VERSION 0.1.0 LANGUAGES CXX)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

option(ENGINE_BUILD_SANDBOX "Build the sandbox application" ON)
option(ENGINE_BUILD_TESTS "Build the unit tests" ON)
option(ENGINE_ENABLE_PROFILING "Enable Tracy profiling when Tracy is available" ON)
option(ENGINE_WARNINGS_AS_ERRORS "Treat warnings as errors in engine targets" OFF)
option(ENGINE_BUILD_GPU_TESTS "Build tests that need a GPU and a display" OFF)
set(ENGINE_GPU_TEST_BACKENDS "vulkan;opengl" CACHE STRING
    "bgfx backends the GPU tests run on (vulkan, opengl, gles; gles needs the bgfx-gles build)")

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(EngineTargets)
include(EngineDependencies)

enable_testing()

add_subdirectory(engine)

if(ENGINE_BUILD_SANDBOX)
  add_subdirectory(sandbox)
endif()

if(ENGINE_BUILD_TESTS)
  add_subdirectory(tests)
endif()
