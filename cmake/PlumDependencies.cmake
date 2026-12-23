# SPDX-License-Identifier: MPL-2.0
if(PLUM_CROSS_BUILT)
  # The cross builds compile their dependencies from source (see PlumCrossDependencies.cmake).
  include(PlumCrossDependencies)
  return()
endif()

find_package(glfw3 3.4 CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(flecs CONFIG REQUIRED)   # engine code assumes the flecs v4 API
set(PLUM_FLECS_TARGET flecs::flecs)  # the web build links flecs::flecs_static
if(PLUM_BUILD_TESTS)
  find_package(GTest CONFIG REQUIRED)
endif()
find_package(Freetype REQUIRED)       # glyph outlines for the Slug text pipeline
find_package(harfbuzz CONFIG REQUIRED)  # text shaping (kerning, ligatures, complex scripts)

# Fruit, libunibreak and AccessKit ship no CMake package: cmake/Find<name>.cmake find them
# (and are installed with PLUM's package for projects using it).
find_package(Fruit REQUIRED)
find_package(Libunibreak REQUIRED)    # where lines of text may break (UAX #14)

# AccessKit (screen readers): optional; only the macOS adapter is written so far.
if(PLUM_ACCESSKIT AND APPLE)
  find_package(AccessKit)
  if(NOT AccessKit_FOUND)
    message(STATUS "AccessKit not found: no screen reader support")
    set(PLUM_ACCESSKIT OFF)
  endif()
else()
  set(PLUM_ACCESSKIT OFF)
endif()

# Tracy is optional: if it is missing the profiling macros compile to nothing.
if(PLUM_ENABLE_PROFILING)
  find_package(Tracy CONFIG QUIET)
  if(NOT Tracy_FOUND)
    message(WARNING "Tracy CMake package not found, profiling disabled")
    set(PLUM_ENABLE_PROFILING OFF)
  endif()
endif()

# bgfx, bx, bimg and the shaderc tool come from nix/bgfx.nix (built via bgfx.cmake).
# The package also provides bgfxToolUtils.cmake (bgfx_compile_shaders) for the shader step.
find_package(bgfx CONFIG REQUIRED)
