# Dependencies for the Emscripten (WebAssembly + WebGL2) build, used from the "web" CMake
# preset inside `nix develop .#web`. Nothing comes from nixpkgs as a library: every
# dependency is built from its pinned source (paths from the dev shell's ENGINE_*_SRC
# variables), with the same target names the native build uses.

foreach(_var ENGINE_BGFX_CMAKE_SRC ENGINE_BX_SRC ENGINE_BIMG_SRC ENGINE_BGFX_SRC
             ENGINE_FLECS_SRC ENGINE_FRUIT_SRC ENGINE_FREETYPE_SRC ENGINE_GLM_INCLUDE
             ENGINE_SHADERC)
  if(NOT DEFINED ENV{${_var}} OR "$ENV{${_var}}" STREQUAL "")
    message(FATAL_ERROR "${_var} is not set: configure the web build inside `nix develop .#web`")
  endif()
endforeach()

# Tracy has no web support; the profiling macros compile to nothing.
set(ENGINE_ENABLE_PROFILING OFF CACHE BOOL "" FORCE)

# The engine uses C++ exceptions; Emscripten disables them unless asked.
add_compile_options(-fexceptions)
add_link_options(-fexceptions)

# glm: header-only.
add_library(glm::glm INTERFACE IMPORTED GLOBAL)
set_target_properties(glm::glm PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "$ENV{ENGINE_GLM_INCLUDE}")

# GLFW: Emscripten's built-in JavaScript port.
add_library(glfw INTERFACE)
target_compile_options(glfw INTERFACE -sUSE_GLFW=3)
target_link_options(glfw INTERFACE -sUSE_GLFW=3)

# flecs: static library from source.
set(FLECS_SHARED OFF CACHE BOOL "" FORCE)
set(FLECS_STATIC ON CACHE BOOL "" FORCE)
set(FLECS_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory("$ENV{ENGINE_FLECS_SRC}" "${CMAKE_BINARY_DIR}/_deps/flecs" EXCLUDE_FROM_ALL SYSTEM)
add_library(flecs::flecs ALIAS flecs_static)

# Fruit: static library from source. It sets include paths per directory, not per
# target, so the alias target adds them.
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(FRUIT_USES_BOOST OFF CACHE BOOL "" FORCE)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "" FORCE)  # Fruit asks for CMake 2.8
add_subdirectory("$ENV{ENGINE_FRUIT_SRC}" "${CMAKE_BINARY_DIR}/_deps/fruit" EXCLUDE_FROM_ALL SYSTEM)
add_library(Fruit::fruit INTERFACE IMPORTED GLOBAL)
set_target_properties(Fruit::fruit PROPERTIES
  INTERFACE_LINK_LIBRARIES fruit
  INTERFACE_INCLUDE_DIRECTORIES "$ENV{ENGINE_FRUIT_SRC}/include;${CMAKE_BINARY_DIR}/_deps/fruit/include"
  # Fruit 3.7.1's meta/wrappers.h uses std::is_abstract without including <type_traits>;
  # libstdc++ pulls it in indirectly, libc++ (Emscripten) does not.
  INTERFACE_COMPILE_OPTIONS "SHELL:-include type_traits")

# FreeType: from source, without its optional compression and PNG/HarfBuzz support.
set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
add_subdirectory("$ENV{ENGINE_FREETYPE_SRC}" "${CMAKE_BINARY_DIR}/_deps/freetype" EXCLUDE_FROM_ALL SYSTEM)
add_library(Freetype::Freetype ALIAS freetype)

# HarfBuzz: its single-file build (src/harfbuzz.cc), no FreeType/GLib/ICU integration
# (the engine hands HarfBuzz the font bytes itself). No threads in this build.
add_library(harfbuzz STATIC "$ENV{ENGINE_HARFBUZZ_SRC}/src/harfbuzz.cc")
target_include_directories(harfbuzz SYSTEM PUBLIC "$ENV{ENGINE_HARFBUZZ_SRC}/src")
target_compile_definitions(harfbuzz PRIVATE HB_NO_MT)
add_library(harfbuzz::harfbuzz ALIAS harfbuzz)

# bgfx, bx, bimg: through bgfx.cmake from the pinned sources. WebGL2 = OpenGL ES 3.0.
set(BGFX_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(BGFX_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BGFX_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BGFX_INSTALL OFF CACHE BOOL "" FORCE)
set(BGFX_CUSTOM_TARGETS OFF CACHE BOOL "" FORCE)
set(BGFX_OPENGLES_VERSION 30 CACHE STRING "" FORCE)
set(BX_DIR "$ENV{ENGINE_BX_SRC}" CACHE PATH "" FORCE)
set(BIMG_DIR "$ENV{ENGINE_BIMG_SRC}" CACHE PATH "" FORCE)
set(BGFX_DIR "$ENV{ENGINE_BGFX_SRC}" CACHE PATH "" FORCE)
add_subdirectory("$ENV{ENGINE_BGFX_CMAKE_SRC}" "${CMAKE_BINARY_DIR}/_deps/bgfx" EXCLUDE_FROM_ALL SYSTEM)
foreach(_lib bgfx bx bimg bimg_decode)
  add_library(bgfx::${_lib} ALIAS ${_lib})
endforeach()

# Shaders are compiled at build time by the native shaderc from the bgfx package.
add_executable(bgfx::shaderc IMPORTED GLOBAL)
set_target_properties(bgfx::shaderc PROPERTIES IMPORTED_LOCATION "$ENV{ENGINE_SHADERC}")
set(BGFX_SHADER_INCLUDE_PATH "$ENV{ENGINE_BGFX_SRC}/src")
include("$ENV{ENGINE_BGFX_CMAKE_SRC}/cmake/bgfxToolUtils.cmake")
