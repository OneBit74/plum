# PLUM's dependencies for the web (Emscripten), built from their pinned sources and
# installed into a prefix with CMake packages, so the web build finds them with
# find_package like the native one, and an installed web PLUM's PlumConfig.cmake can find
# them again. cmake/PlumWebDependencies.cmake configures, builds and installs this project
# when the prefix is missing or its sources changed.
#
# Sources come from these variables (`nix develop .#web` sets them as environment
# variables; they can also be passed with -D): PLUM_FLECS_SRC, PLUM_FRUIT_SRC,
# PLUM_FREETYPE_SRC, PLUM_HARFBUZZ_SRC, PLUM_GLM_INCLUDE, PLUM_BGFX_CMAKE_SRC, PLUM_BX_SRC,
# PLUM_BIMG_SRC, PLUM_BGFX_SRC.
#
# Installed packages: flecs, Fruit (headers and library; PLUM's FindFruit.cmake finds it),
# freetype, harfbuzz, glm, bgfx (bgfx::bgfx, bx, bimg, bimg_decode).
cmake_minimum_required(VERSION 3.28)
project(PlumWebDependencies LANGUAGES C CXX)

if(NOT EMSCRIPTEN)
  message(FATAL_ERROR "PlumWebDependencies is for Emscripten builds (use the web toolchain)")
endif()

foreach(var PLUM_FLECS_SRC PLUM_FRUIT_SRC PLUM_FREETYPE_SRC PLUM_HARFBUZZ_SRC PLUM_GLM_INCLUDE
            PLUM_BGFX_CMAKE_SRC PLUM_BX_SRC PLUM_BIMG_SRC PLUM_BGFX_SRC)
  if(NOT ${var})
    set(${var} "$ENV{${var}}")
  endif()
  if(NOT ${var})
    message(FATAL_ERROR "${var} is not set: build inside `nix develop .#web` or pass -D${var}=<dir>")
  endif()
endforeach()

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

# PLUM uses C++ exceptions; Emscripten disables them unless asked. Code that throws through
# these libraries' frames must be compiled with them too.
add_compile_options(-fexceptions)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

# flecs: its own install rules (flecs::flecs_static, lib/cmake/flecs).
set(FLECS_SHARED OFF CACHE BOOL "" FORCE)
set(FLECS_STATIC ON CACHE BOOL "" FORCE)
set(FLECS_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory("${PLUM_FLECS_SRC}" flecs SYSTEM)

# Fruit: installs headers and its library, no CMake package.
set(FRUIT_USES_BOOST OFF CACHE BOOL "" FORCE)
set(FRUIT_TESTS_USE_PRECOMPILED_HEADERS OFF CACHE BOOL "" FORCE)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "" FORCE)  # Fruit asks for CMake 2.8
add_subdirectory("${PLUM_FRUIT_SRC}" fruit SYSTEM)

# FreeType without its optional compression and PNG/HarfBuzz support (freetype::freetype... as
# its own package names it: target "freetype", lib/cmake/freetype).
set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
add_subdirectory("${PLUM_FREETYPE_SRC}" freetype SYSTEM)

# bgfx, bx, bimg through bgfx.cmake (bgfx::*, lib/cmake/bgfx). WebGL2 = OpenGL ES 3.0. The
# shaders are compiled by the native shaderc, so no tools here.
set(BGFX_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(BGFX_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BGFX_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BGFX_INSTALL ON CACHE BOOL "" FORCE)
set(BGFX_CUSTOM_TARGETS OFF CACHE BOOL "" FORCE)
set(BGFX_OPENGLES_VERSION 30 CACHE STRING "" FORCE)
set(BX_DIR "${PLUM_BX_SRC}" CACHE PATH "" FORCE)
set(BIMG_DIR "${PLUM_BIMG_SRC}" CACHE PATH "" FORCE)
set(BGFX_DIR "${PLUM_BGFX_SRC}" CACHE PATH "" FORCE)
add_subdirectory("${PLUM_BGFX_CMAKE_SRC}" bgfx SYSTEM)

# HarfBuzz: its single-file build (src/harfbuzz.cc), no FreeType/GLib/ICU integration (PLUM
# hands HarfBuzz the font bytes itself), no threads. Package harfbuzz, target
# harfbuzz::harfbuzz, headers in include/harfbuzz (as its own install lays them out).
add_library(harfbuzz STATIC "${PLUM_HARFBUZZ_SRC}/src/harfbuzz.cc")
target_include_directories(harfbuzz SYSTEM PUBLIC
  $<BUILD_INTERFACE:${PLUM_HARFBUZZ_SRC}/src>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/harfbuzz>)
target_compile_definitions(harfbuzz PRIVATE HB_NO_MT)
file(GLOB harfbuzz_headers "${PLUM_HARFBUZZ_SRC}/src/hb.h" "${PLUM_HARFBUZZ_SRC}/src/hb-*.h")
install(FILES ${harfbuzz_headers} DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/harfbuzz)
install(TARGETS harfbuzz EXPORT harfbuzz-targets ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(EXPORT harfbuzz-targets NAMESPACE harfbuzz:: FILE harfbuzzConfig.cmake
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/harfbuzz)

# glm: header-only. Package glm, target glm::glm.
add_library(glm INTERFACE)
target_include_directories(glm INTERFACE $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
install(DIRECTORY "${PLUM_GLM_INCLUDE}/glm" DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(TARGETS glm EXPORT glm-targets)
install(EXPORT glm-targets NAMESPACE glm:: FILE glmConfig.cmake DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/glm)
