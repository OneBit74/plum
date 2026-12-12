find_package(PkgConfig REQUIRED)
find_package(glfw3 3.4 CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(flecs CONFIG REQUIRED)   # engine code assumes the flecs v4 API
find_package(GTest CONFIG REQUIRED)

# Fruit ships a pkg-config file. GLOBAL makes the imported target visible in subdirectories.
pkg_check_modules(fruit REQUIRED IMPORTED_TARGET GLOBAL fruit)

# Tracy is optional: if it is missing the profiling macros compile to nothing.
if(ENGINE_ENABLE_PROFILING)
  find_package(Tracy CONFIG QUIET)
  if(NOT Tracy_FOUND)
    message(WARNING "Tracy CMake package not found, profiling disabled")
    set(ENGINE_ENABLE_PROFILING OFF)
  endif()
endif()

# bgfx comes from bgfx.cmake, which also builds shaderc for us.
# Inside nix, ENGINE_BGFX_CMAKE_SRC points at the pinned flake input so no network is needed.
include(FetchContent)
if(DEFINED ENV{ENGINE_BGFX_CMAKE_SRC} AND NOT "$ENV{ENGINE_BGFX_CMAKE_SRC}" STREQUAL "")
  set(FETCHCONTENT_SOURCE_DIR_BGFX_CMAKE "$ENV{ENGINE_BGFX_CMAKE_SRC}" CACHE PATH "" FORCE)
endif()

set(BGFX_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BGFX_BUILD_TOOLS ON CACHE BOOL "" FORCE)
set(BGFX_INSTALL OFF CACHE BOOL "" FORCE)
set(BGFX_CUSTOM_TARGETS OFF CACHE BOOL "" FORCE)

FetchContent_Declare(bgfx_cmake
  GIT_REPOSITORY https://github.com/bkaradzic/bgfx.cmake.git
  GIT_TAG master # TODO: pin a release tag when building outside nix
  GIT_SHALLOW ON)
FetchContent_MakeAvailable(bgfx_cmake)
