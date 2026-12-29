# SPDX-License-Identifier: MPL-2.0
cmake_minimum_required(VERSION 3.28)
# The version is in plum/core/version.hpp, for programs too.
file(STRINGS plum/core/include/plum/core/version.hpp _plum_version REGEX "^#define PLUM_VERSION_[A-Z]+ [0-9]+$")
list(TRANSFORM _plum_version REPLACE "^.* " "")
list(JOIN _plum_version "." _plum_version)
project(Plum VERSION ${_plum_version} LANGUAGES CXX)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

option(PLUM_BUILD_SANDBOX "Build the sandbox application" ON)
option(PLUM_BUILD_TESTS "Build the unit tests" ON)
option(PLUM_ENABLE_PROFILING "Enable Tracy profiling when Tracy is available" ON)
option(PLUM_PROFILE_MEMORY "Report global new/delete to Tracy in the sandbox and the bench (needs profiling)" OFF)
option(PLUM_WARNINGS_AS_ERRORS "Treat warnings as errors in engine targets" OFF)
option(PLUM_INSTALL "Install the libraries, headers and the CMake package (find_package(Plum))" ON)
option(PLUM_BUILD_GPU_TESTS "Build tests that need a GPU and a display" OFF)
# Dev mode and the Inspector (plum/dev; docs/design/dev-mode-and-templates.md). Off: the
# dev API compiles to empty inline functions and UiSystem has no dev hook at all.
option(PLUM_DEV_TOOLS "Build dev mode and the Inspector (plum/dev)" OFF)
option(PLUM_ACCESSKIT "Expose the UI to screen readers through AccessKit when it is found" ON)
if(APPLE)
  set(_engine_default_gpu_backends "metal")
else()
  set(_engine_default_gpu_backends "vulkan;opengl")
endif()
set(PLUM_GPU_TEST_BACKENDS "${_engine_default_gpu_backends}" CACHE STRING
    "bgfx backends the GPU tests run on (vulkan, opengl, gles, metal, direct3d11; gles needs the bgfx-gles build)")

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# Editors and clangd look for compile_commands.json in the source root. The debug preset
# links it there; other build directories leave the link alone so they do not fight over it.
option(PLUM_LINK_COMPILE_COMMANDS "Link compile_commands.json of this build into the source root" OFF)
if(PLUM_LINK_COMPILE_COMMANDS AND PROJECT_IS_TOP_LEVEL)
  file(CREATE_LINK "${CMAKE_BINARY_DIR}/compile_commands.json"
       "${CMAKE_SOURCE_DIR}/compile_commands.json" SYMBOLIC)
endif()
# The engine uses no C++ modules: looking for them costs a step per file with GCC, and under
# nix on macOS it fails (the unwrapped clang-scan-deps lacks libc++'s include paths).
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

# The web, Windows, portable Linux and macOS SDK builds make their dependencies from source and
# install them with PLUM. PLUM_LINUX_PORTABLE and PLUM_MACOS_SDK come from cmake/toolchains.
if(EMSCRIPTEN OR PLUM_LINUX_PORTABLE OR PLUM_MACOS_SDK OR (WIN32 AND CMAKE_CROSSCOMPILING))
  set(PLUM_CROSS_BUILT ON)
else()
  set(PLUM_CROSS_BUILT OFF)
endif()

# What has no component of its own is for projects using PLUM; the sandbox has one
# (plum_package in sandbox/CMakeLists.txt).
set(CMAKE_INSTALL_DEFAULT_COMPONENT_NAME plum-sdk)

set_property(GLOBAL PROPERTY PLUM_VERSION "${PROJECT_VERSION}")  # for plum_widget_library()

# The dev shell's compiler cache serves all worktrees (flake.nix): debug information that names
# files relative to the checkout, or a debugger would open those of the worktree that compiled
# them first. Start it in the checkout's top directory.
if(PROJECT_IS_TOP_LEVEL AND DEFINED ENV{CCACHE_BASEDIR})
  add_compile_options("-ffile-prefix-map=${PROJECT_SOURCE_DIR}=.")
endif()

include(PlumNixCache)
include(PlumTargets)
include(PlumTemplates)
include(PlumShaders)
include(PlumApp)
include(PlumWords)
include(PlumDependencies)

# What a program using PLUM has to pass on (plum_package; PlumConfig.cmake makes the same list).
set(PLUM_NOTICE_OPTIONS)
if(PLUM_ACCESSKIT)
  list(APPEND PLUM_NOTICE_OPTIONS accesskit)
endif()
if(PLUM_ENABLE_PROFILING)
  list(APPEND PLUM_NOTICE_OPTIONS profiling)
endif()
plum_collect_notices(PLUM_NOTICES "${PROJECT_SOURCE_DIR}" "${PROJECT_BINARY_DIR}/notices" OPTIONS ${PLUM_NOTICE_OPTIONS})
if(NOT PROJECT_IS_TOP_LEVEL)
  set(PLUM_NOTICES "${PLUM_NOTICES}" PARENT_SCOPE)  # for plum_package() in the project that added this one
endif()

if(EMSCRIPTEN)
  # nixpkgs pairs Emscripten with a Binaryen one version newer than the one it names, which
  # Emscripten allows in its own CI; every link would warn. flake.lock pins both.
  add_link_options(-Wno-version-check)
endif()

plum_add_word_lists("${PROJECT_SOURCE_DIR}/plum/text/words")

enable_testing()

add_subdirectory(plum)
add_subdirectory(docs/examples)

if(PLUM_BUILD_SANDBOX OR PLUM_BUILD_TESTS)
  add_subdirectory(widget-template)  # its library: the sandbox shows it, the tests drive it
  plum_target_defaults(my_widgets)
endif()

if(PLUM_BUILD_SANDBOX)
  add_subdirectory(sandbox)
  add_subdirectory(examples)
  add_subdirectory(tutorial)
  if(NOT EMSCRIPTEN)
    add_subdirectory(bench)
  endif()
endif()

if(PLUM_BUILD_TESTS)
  add_subdirectory(tests)
endif()
