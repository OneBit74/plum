# SPDX-License-Identifier: MPL-2.0
# PLUM's dependencies for the cross builds (the web with Emscripten, Windows, portable Linux) and macOS' SDK, built from their pinned sources and
# installed into a prefix with CMake packages, so the build finds them with
# find_package like the native one, and an installed cross-built PLUM's PlumConfig.cmake can find
# them again. cmake/PlumCrossDependencies.cmake configures, builds and installs this project
# when the prefix is missing or its sources changed.
#
# Sources come from these variables (`nix develop .#web`, `.#windows`, `.#linux-portable` and `.#macos-sdk` set them as environment
# variables; they can also be passed with -D): PLUM_FLECS_SRC, PLUM_FRUIT_SRC,
# PLUM_FREETYPE_SRC, PLUM_HARFBUZZ_SRC, PLUM_LIBUNIBREAK_SRC, PLUM_GLM_INCLUDE,
# PLUM_BGFX_CMAKE_SRC, PLUM_BX_SRC, PLUM_BIMG_SRC, PLUM_BGFX_SRC, and except for the web PLUM_GLFW_SRC
# and PLUM_ACCESSKIT_DIR (built already, by nix/accesskit-c-cross.nix or nix/accesskit-c.nix: it needs a Rust compiler).
#
# Installed packages: flecs, Fruit and libunibreak (headers and library; PLUM's Find<name>.cmake find them),
# freetype, harfbuzz, glm, bgfx (bgfx::bgfx, bx, bimg, bimg_decode), except on the web glfw3; their licenses in
# share/licenses/plum.
cmake_minimum_required(VERSION 3.28)
project(PlumCrossDependencies LANGUAGES C CXX)

if(NOT EMSCRIPTEN AND NOT WIN32 AND NOT PLUM_LINUX_PORTABLE AND NOT PLUM_MACOS_SDK)
  message(FATAL_ERROR "PlumCrossDependencies is for the web, Windows, portable Linux and macOS SDK builds (use their toolchain files)")
endif()

set(source_vars PLUM_FLECS_SRC PLUM_FRUIT_SRC PLUM_FREETYPE_SRC PLUM_HARFBUZZ_SRC PLUM_LIBUNIBREAK_SRC
            PLUM_GLM_INCLUDE PLUM_BGFX_CMAKE_SRC PLUM_BX_SRC PLUM_BIMG_SRC PLUM_BGFX_SRC)
if(NOT EMSCRIPTEN)
  list(APPEND source_vars PLUM_GLFW_SRC PLUM_ACCESSKIT_DIR)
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
# Windows gets Vulkan, Direct3D 11 and OpenGL 4.3 (naming renderers switches the others off,
# bgfx's config.h). Asked for no backend, bgfx takes Direct3D; PLUM asks for Vulkan.
# The shaders are compiled by the native shaderc, so no tools here.
set(BGFX_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(BGFX_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BGFX_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BGFX_INSTALL ON CACHE BOOL "" FORCE)
set(BGFX_CUSTOM_TARGETS OFF CACHE BOOL "" FORCE)
if(EMSCRIPTEN)
  set(BGFX_OPENGLES_VERSION 30 CACHE STRING "" FORCE)
elseif(PLUM_LINUX_PORTABLE)
  # Vulkan and OpenGL are bgfx's own choice on Linux. PLUM's windows are X11 ones there.
  set(BGFX_WITH_WAYLAND OFF CACHE BOOL "" FORCE)
elseif(NOT PLUM_MACOS_SDK)  # Metal is bgfx's own choice on macOS
  add_compile_definitions(BGFX_CONFIG_RENDERER_VULKAN=1 BGFX_CONFIG_RENDERER_DIRECT3D11=1 BGFX_CONFIG_RENDERER_OPENGL=43)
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

# libunibreak has no CMake build: its library sources (src/Makefile.am), as a C library.
set(unibreak_sources unibreakbase unibreakdef linebreak linebreakdata linebreakdef eastasianwidthdef emojidef
  graphemebreak wordbreak)
list(TRANSFORM unibreak_sources PREPEND "${PLUM_LIBUNIBREAK_SRC}/src/")
list(TRANSFORM unibreak_sources APPEND ".c")
add_library(unibreak STATIC ${unibreak_sources})
foreach(header unibreakbase unibreakdef linebreak linebreakdef eastasianwidthdef graphemebreak wordbreak)
  install(FILES "${PLUM_LIBUNIBREAK_SRC}/src/${header}.h" DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
endforeach()
install(TARGETS unibreak ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})

# glm: header-only. Package glm, target glm::glm.
add_library(glm INTERFACE)
target_include_directories(glm INTERFACE $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
install(DIRECTORY "${PLUM_GLM_INCLUDE}/glm" DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
  PATTERN CMakeLists.txt EXCLUDE)
install(TARGETS glm EXPORT glm-targets)
install(EXPORT glm-targets NAMESPACE glm:: FILE glmConfig.cmake DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/glm)

# GLFW: its own package (glfw3, target "glfw"). The web uses Emscripten's port.
if(NOT EMSCRIPTEN)
  set(GLFW_BUILD_WAYLAND OFF CACHE BOOL "" FORCE)  # Linux: X11 (XWayland on Wayland desktops)
  if(PLUM_LINUX_PORTABLE)
    # Names, not the sysroot's files: GLFW's package mentions them to the projects using it.
    set(RT_LIBRARY rt CACHE STRING "" FORCE)
    set(MATH_LIBRARY m CACHE STRING "" FORCE)
  endif()
  set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
  add_subdirectory("${PLUM_GLFW_SRC}" glfw SYSTEM)
endif()

# AccessKit: header and library; PLUM's FindAccessKit.cmake finds them.
if(NOT EMSCRIPTEN)
  install(FILES "${PLUM_ACCESSKIT_DIR}/include/accesskit.h" DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(FILES "${PLUM_ACCESSKIT_DIR}/lib/libaccesskit.a" DESTINATION ${CMAKE_INSTALL_LIBDIR})
endif()

# Programs contain these libraries, so what is given away needs their licenses (the ones of
# what bgfx, bx and bimg bundle included).
foreach(var IN LISTS source_vars)
  if(var STREQUAL "PLUM_BGFX_CMAKE_SRC")
    continue()
  endif()
  string(REGEX REPLACE "^PLUM_(.*)_(SRC|INCLUDE|DIR)$" "\\1" name ${var})
  string(TOLOWER ${name} name)
  file(GLOB_RECURSE files RELATIVE "${${var}}" "${${var}}/LICENSE*" "${${var}}/LICENCE*" "${${var}}/COPYING*" "${${var}}/copying.txt"
    "${${var}}/FTL.TXT")
  list(FILTER files EXCLUDE REGEX "(^|/)(examples|tests?|tools|perf|bazel)/")
  foreach(file IN LISTS files)
    get_filename_component(directory "${file}" DIRECTORY)
    install(FILES "${${var}}/${file}" DESTINATION "share/licenses/plum/${name}/${directory}")
  endforeach()
endforeach()
if(PLUM_LINUX_PORTABLE)
  install(FILES "${PLUM_LINUX_TOOLCHAIN}/licenses/libcxx.txt" DESTINATION share/licenses/plum)
endif()
