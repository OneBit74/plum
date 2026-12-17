cmake_minimum_required(VERSION 3.28)
project(Engine VERSION 0.1.0 LANGUAGES CXX)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

option(ENGINE_BUILD_SANDBOX "Build the sandbox application" ON)
option(ENGINE_BUILD_TESTS "Build the unit tests" ON)
option(ENGINE_ENABLE_PROFILING "Enable Tracy profiling when Tracy is available" ON)
option(ENGINE_PROFILE_MEMORY "Report global new/delete to Tracy in the sandbox and the bench (needs profiling)" OFF)
option(ENGINE_WARNINGS_AS_ERRORS "Treat warnings as errors in engine targets" OFF)
option(ENGINE_BUILD_GPU_TESTS "Build tests that need a GPU and a display" OFF)
option(ENGINE_ACCESSKIT "Expose the UI to screen readers through AccessKit when it is found (macOS for now)" ON)
if(APPLE)
  set(_engine_default_gpu_backends "metal")
else()
  set(_engine_default_gpu_backends "vulkan;opengl")
endif()
set(ENGINE_GPU_TEST_BACKENDS "${_engine_default_gpu_backends}" CACHE STRING
    "bgfx backends the GPU tests run on (vulkan, opengl, gles, metal; gles needs the bgfx-gles build)")

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# Editors and clangd look for compile_commands.json in the source root. The debug preset
# links it there; other build directories leave the link alone so they do not fight over it.
option(ENGINE_LINK_COMPILE_COMMANDS "Link compile_commands.json of this build into the source root" OFF)
if(ENGINE_LINK_COMPILE_COMMANDS AND PROJECT_IS_TOP_LEVEL)
  file(CREATE_LINK "${CMAKE_BINARY_DIR}/compile_commands.json"
       "${CMAKE_SOURCE_DIR}/compile_commands.json" SYMBOLIC)
endif()
if(APPLE)
  # The engine uses no C++ modules. Under nix on macOS CMake finds the unwrapped
  # clang-scan-deps, which lacks libc++'s include paths, so the scan step fails.
  set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
endif()

include(EngineTargets)
include(EngineDependencies)

enable_testing()

add_subdirectory(engine)
add_subdirectory(docs/examples)

if(ENGINE_BUILD_SANDBOX)
  add_subdirectory(sandbox)
  add_subdirectory(examples)
  if(NOT EMSCRIPTEN)
    add_subdirectory(bench)
  endif()
endif()

if(ENGINE_BUILD_TESTS)
  add_subdirectory(tests)
endif()
