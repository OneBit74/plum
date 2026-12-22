# SPDX-License-Identifier: MPL-2.0
# PLUM's dependencies for the cross builds (the web with Emscripten, Windows), built from their pinned sources and
# installed into a prefix with CMake packages, so the build finds them with
# find_package like the native one, and an installed cross-built PLUM's PlumConfig.cmake can find
# them again. cmake/PlumCrossDependencies.cmake configures, builds and installs this project
# when the prefix is missing or its sources changed.
#
# Sources come from these variables (`nix develop .#web` and `.#windows` set them as environment
# variables; they can also be passed with -D): PLUM_FLECS_SRC, PLUM_FRUIT_SRC,
# PLUM_FREETYPE_SRC, PLUM_HARFBUZZ_SRC, PLUM_GLM_INCLUDE, PLUM_BGFX_CMAKE_SRC, PLUM_BX_SRC,
# PLUM_BIMG_SRC, PLUM_BGFX_SRC, and for Windows PLUM_GLFW_SRC.
#
# Installed packages: flecs, Fruit (headers and library; PLUM's FindFruit.cmake finds it),
# freetype, harfbuzz, glm, bgfx (bgfx::bgfx, bx, bimg, bimg_decode), on Windows glfw3.
cmake_minimum_required(VERSION 3.28)
project(PlumCrossDependencies LANGUAGES C CXX)

if(NOT EMSCRIPTEN AND NOT WIN32)
  message(FATAL_ERROR "PlumCrossDependencies is for the web and Windows builds (use their toolchain files)")
endif()

set(source_vars PLUM_FLECS_SRC PLUM_FRUIT_SRC PLUM_FREETYPE_SRC PLUM_HARFBUZZ_SRC PLUM_GLM_INCLUDE
            PLUM_BGFX_CMAKE_SRC PLUM_BX_SRC PLUM_BIMG_SRC PLUM_BGFX_SRC)
if(WIN32)
  list(APPEND source_vars PLUM_GLFW_SRC)
endif()
foreach(var IN LISTS source_vars)
  if(NOT ${var})
    set(${var} "$ENV{${var}}")
  endif()
  if(NOT ${var})
    message(FATAL_ERROR "${var} is not set: build inside the nix shell or pass -D${var}=<dir>")
  endif()
endforeach()

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

# PLUM uses C++ exceptions; Emscripten disables them unless asked. Code that throws through
# these libraries' frames must be compiled with them too.
if(EMSCRIPTEN)
  add_compile_options(-fexceptions)
else()
  # libc++, like macOS and the web: Fruit uses std::is_abstract without <type_traits>.
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include type_traits>")
endif()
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

# bgfx, bx, bimg through bgfx.cmake (bgfx::*, lib/cmake/bgfx). WebGL2 = OpenGL ES 3.0.
# Windows gets Vulkan, with OpenGL 4.3 when there is no Vulkan driver: Direct3D's shaders
# need Microsoft's compiler, which shaderc only has on Windows, and bgfx would prefer
# Direct3D if it were built in (naming renderers switches the others off, bgfx's config.h).
# The shaders are compiled by the native shaderc, so no tools here.
set(BGFX_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(BGFX_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BGFX_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BGFX_INSTALL ON CACHE BOOL "" FORCE)
set(BGFX_CUSTOM_TARGETS OFF CACHE BOOL "" FORCE)
if(EMSCRIPTEN)
  set(BGFX_OPENGLES_VERSION 30 CACHE STRING "" FORCE)
else()
  add_compile_definitions(BGFX_CONFIG_RENDERER_VULKAN=1 BGFX_CONFIG_RENDERER_OPENGL=43)
endif()
set(BX_DIR "${PLUM_BX_SRC}" CACHE PATH "" FORCE)
set(BIMG_DIR "${PLUM_BIMG_SRC}" CACHE PATH "" FORCE)
set(BGFX_DIR "${PLUM_BGFX_SRC}" CACHE PATH "" FORCE)
add_subdirectory("${PLUM_BGFX_CMAKE_SRC}" bgfx SYSTEM)

# HarfBuzz: its single-file build (src/harfbuzz.cc), no FreeType/GLib/ICU integration (PLUM
# hands HarfBuzz the font bytes itself), on the web no threads. Package harfbuzz, target
# harfbuzz::harfbuzz, headers in include/harfbuzz (as its own install lays them out).
add_library(harfbuzz STATIC "${PLUM_HARFBUZZ_SRC}/src/harfbuzz.cc")
target_include_directories(harfbuzz SYSTEM PUBLIC
  $<BUILD_INTERFACE:${PLUM_HARFBUZZ_SRC}/src>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/harfbuzz>)
if(EMSCRIPTEN)
  target_compile_definitions(harfbuzz PRIVATE HB_NO_MT)
endif()
file(GLOB harfbuzz_headers "${PLUM_HARFBUZZ_SRC}/src/hb.h" "${PLUM_HARFBUZZ_SRC}/src/hb-*.h")
install(FILES ${harfbuzz_headers} DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/harfbuzz)
install(TARGETS harfbuzz EXPORT harfbuzz-targets ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(EXPORT harfbuzz-targets NAMESPACE harfbuzz:: FILE harfbuzzConfig.cmake
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/harfbuzz)

# glm: header-only. Package glm, target glm::glm.
add_library(glm INTERFACE)
target_include_directories(glm INTERFACE $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
install(DIRECTORY "${PLUM_GLM_INCLUDE}/glm" DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
  PATTERN CMakeLists.txt EXCLUDE)
install(TARGETS glm EXPORT glm-targets)
install(EXPORT glm-targets NAMESPACE glm:: FILE glmConfig.cmake DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/glm)

# GLFW: its own package (glfw3, target "glfw"). The web uses Emscripten's port.
if(WIN32)
  set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
  add_subdirectory("${PLUM_GLFW_SRC}" glfw SYSTEM)
endif()
