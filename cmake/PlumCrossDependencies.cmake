# SPDX-License-Identifier: MPL-2.0
# Dependencies for the cross builds: Emscripten (WebAssembly + WebGL2; "web" CMake preset
# inside `nix develop .#web`), Windows ("windows" preset inside `nix develop .#windows`),
# Linux programs for other distributions ("linux-portable" inside `nix develop .#linux-portable`)
# and the SDK for macOS without nix ("macos-sdk" inside `nix develop .#macos-sdk`).
# Nothing comes from nixpkgs as a library: the dependencies are built from their pinned sources by cmake/cross-dependencies into a prefix
# (CMake packages), then found with find_package like in the native build. An installed
# cross-built PLUM's PlumConfig.cmake finds them in that prefix again.
#
# PLUM_CROSS_DEPENDENCIES_PREFIX: where they are (default: inside this build). With
# PLUM_CROSS_DEPENDENCIES_BUILD (on by default) this build makes them at configure time when
# the prefix is missing or their sources changed; turn it off to use a prefix built
# elsewhere.

set(PLUM_CROSS_DEPENDENCIES_PREFIX "${CMAKE_BINARY_DIR}/cross-dependencies/prefix" CACHE PATH
    "Prefix with PLUM's cross-built dependencies (cmake/cross-dependencies)")
option(PLUM_CROSS_DEPENDENCIES_BUILD "Build the dependencies into PLUM_CROSS_DEPENDENCIES_PREFIX when needed" ON)

# Tracy has no web support and is not built for the others; the profiling macros compile to nothing.
set(PLUM_ENABLE_PROFILING OFF CACHE BOOL "" FORCE)

if(EMSCRIPTEN)
  set(PLUM_ACCESSKIT OFF)  # screen readers read a hidden copy of the tree in the page
  set(_shell web)
  # The engine uses C++ exceptions; Emscripten disables them unless asked (plum_core passes
  # this on to programs using PLUM, see plum/core/CMakeLists.txt).
  add_compile_options(-fexceptions)
  add_link_options(-fexceptions)
elseif(WIN32)
  set(_shell windows)
elseif(PLUM_MACOS_SDK)
  set(_shell macos-sdk)
else()
  set(_shell linux-portable)
endif()

if(PLUM_CROSS_DEPENDENCIES_BUILD)
  set(_sources)
  set(_source_vars PLUM_FLECS_SRC PLUM_FRUIT_SRC PLUM_FREETYPE_SRC PLUM_HARFBUZZ_SRC PLUM_LIBUNIBREAK_SRC
               PLUM_GLM_INCLUDE PLUM_BGFX_CMAKE_SRC PLUM_BX_SRC PLUM_BIMG_SRC PLUM_BGFX_SRC)
  if(NOT EMSCRIPTEN)
    # The web uses Emscripten's port of GLFW, and no AccessKit.
    list(APPEND _source_vars PLUM_GLFW_SRC PLUM_ACCESSKIT_DIR)
  endif()
  foreach(_var IN LISTS _source_vars)
    if(NOT DEFINED ENV{${_var}} OR "$ENV{${_var}}" STREQUAL "")
      message(FATAL_ERROR "${_var} is not set: configure this build inside `nix develop .#${_shell}`")
    endif()
    string(APPEND _sources "${_var}=$ENV{${_var}}\n")
  endforeach()
  # Rebuilt when a source (a nix store path: a pinned version), the project or the
  # compiler changes.
  file(SHA256 "${PROJECT_SOURCE_DIR}/cmake/cross-dependencies/CMakeLists.txt" _project_hash)
  string(SHA256 _stamp "${_sources}${_project_hash}${CMAKE_CXX_COMPILER}${CMAKE_TOOLCHAIN_FILE}")
  set(_stamp_file "${PLUM_CROSS_DEPENDENCIES_PREFIX}/plum-cross-dependencies.stamp")
  set(_old_stamp)
  if(EXISTS "${_stamp_file}")
    file(READ "${_stamp_file}" _old_stamp)
  endif()
  if(NOT _old_stamp STREQUAL _stamp)
    message(STATUS "Building the dependencies into ${PLUM_CROSS_DEPENDENCIES_PREFIX} (once)")
    set(_build "${CMAKE_BINARY_DIR}/cross-dependencies/build")
    # The build too: CMake keeps the compiler and library paths of the first run in it.
    file(REMOVE_RECURSE "${PLUM_CROSS_DEPENDENCIES_PREFIX}" "${_build}")
    execute_process(
      COMMAND ${CMAKE_COMMAND} -S "${PROJECT_SOURCE_DIR}/cmake/cross-dependencies" -B "${_build}"
        -G "${CMAKE_GENERATOR}" "-DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}"
        -DCMAKE_BUILD_TYPE=Release "-DCMAKE_INSTALL_PREFIX=${PLUM_CROSS_DEPENDENCIES_PREFIX}"
      RESULT_VARIABLE _result)
    if(_result EQUAL 0)
      execute_process(COMMAND ${CMAKE_COMMAND} --build "${_build}" --target install
                      RESULT_VARIABLE _result OUTPUT_QUIET)
    endif()
    if(NOT _result EQUAL 0)
      message(FATAL_ERROR "Building the dependencies failed (${_result}); see ${_build}")
    endif()
    file(WRITE "${_stamp_file}" "${_stamp}")
  endif()
endif()

# The cross toolchains find packages and libraries only below CMAKE_FIND_ROOT_PATH.
list(APPEND CMAKE_FIND_ROOT_PATH "${PLUM_CROSS_DEPENDENCIES_PREFIX}")
list(APPEND CMAKE_PREFIX_PATH "${PLUM_CROSS_DEPENDENCIES_PREFIX}")

find_package(glm CONFIG REQUIRED)
find_package(flecs CONFIG REQUIRED)
set(PLUM_FLECS_TARGET flecs::flecs_static)  # flecs' own package names its static library so
find_package(Freetype REQUIRED)
find_package(harfbuzz CONFIG REQUIRED)
find_package(Fruit REQUIRED)
find_package(Libunibreak REQUIRED)
if(PLUM_ACCESSKIT)
  find_package(AccessKit REQUIRED)
endif()

# Shaders are compiled at build time by the native shaderc from the bgfx package. Defined
# before find_package(bgfx), which otherwise looks for a shaderc to run on this machine.
if(NOT DEFINED ENV{PLUM_SHADERC} OR "$ENV{PLUM_SHADERC}" STREQUAL "")
  message(FATAL_ERROR "PLUM_SHADERC is not set: configure this build inside `nix develop .#${_shell}`")
endif()
add_executable(bgfx::shaderc IMPORTED GLOBAL)
set_target_properties(bgfx::shaderc PROPERTIES IMPORTED_LOCATION "$ENV{PLUM_SHADERC}")
find_package(bgfx CONFIG REQUIRED)  # also sets BGFX_SHADER_INCLUDE_PATH, bgfx_compile_shaders

if(EMSCRIPTEN)
  # GLFW: Emscripten's built-in JavaScript port (PlumConfig.cmake makes the same target).
  add_library(glfw INTERFACE IMPORTED GLOBAL)
  set_target_properties(glfw PROPERTIES INTERFACE_LINK_OPTIONS "-sUSE_GLFW=3")
else()
  find_package(glfw3 3.4 CONFIG REQUIRED)
  if(PLUM_BUILD_TESTS)
    # Part of this build, not of the prefix: the installed package copies the prefix.
    if(NOT DEFINED ENV{PLUM_GTEST_SRC} OR "$ENV{PLUM_GTEST_SRC}" STREQUAL "")
      message(FATAL_ERROR "PLUM_GTEST_SRC is not set: configure this build inside `nix develop .#${_shell}`")
    endif()
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    add_subdirectory("$ENV{PLUM_GTEST_SRC}" "${CMAKE_BINARY_DIR}/googletest" EXCLUDE_FROM_ALL SYSTEM)
  endif()
endif()
