# SPDX-License-Identifier: MPL-2.0
# plum_add_shaders(<target> <directory> [NAME <name>])
#
# Compiles every fragment shader (*.sc, subdirectories too) of <directory> for the graphics
# APIs of the platform into <target> and gives it a header <name>.hpp (default:
# <target>_shaders) with
#
#   std::span<const plum::MaterialShader> <name>();
#
# for plum::registerMaterials (plum/ecs/scene.hpp) or IRenderer::addMaterial. A material is
# called as its file, without .sc: "wave", "effects/glow". What a file holds:
# plum/render/shaders/material.sh, and the guide, "Materials". Code that several share goes into
# *.glsl (or *.sh) files of the directory. Files added, removed or changed are noticed by the next build;
# one that does not compile fails it with the file's name.
#
# Uses bgfx's shaderc, which comes with PLUM's native package. A package for another system
# (web, Windows, portable Linux) has none: set PLUM_SHADERC, as CMake or environment variable,
# to one of the same bgfx version that runs on this machine.
#
# Windows programs run on Vulkan, Direct3D 11 or OpenGL. Shaders for Direct3D take Microsoft's
# compiler: set PLUM_SHADERC_D3D, as CMake or environment variable, to a shaderc that has it
# (`nix build .#shaderc-d3d` of PLUM makes one that runs in Wine). Without one the program
# builds all the same, and its materials show the checkerboard on Direct3D.
function(plum_add_shaders target directory)
  # DXBC (for the engine): a directory with the shaders made by tools/d3d-shaders.sh.
  cmake_parse_arguments(PARSE_ARGV 2 arg "" "NAME;DXBC" "")
  if(arg_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "plum_add_shaders: unknown arguments ${arg_UNPARSED_ARGUMENTS}")
  endif()
  set(name "${arg_NAME}")
  if(NOT name)
    string(MAKE_C_IDENTIFIER "${target}_shaders" name)
  endif()
  get_filename_component(directory "${directory}" ABSOLUTE)
  if(NOT IS_DIRECTORY "${directory}")
    message(FATAL_ERROR "plum_add_shaders: no directory ${directory}")
  endif()

  if(PLUM_SHADERC)
    set(shaderc "${PLUM_SHADERC}")
  elseif(NOT "$ENV{PLUM_SHADERC}" STREQUAL "")
    set(shaderc "$ENV{PLUM_SHADERC}")
  elseif(TARGET bgfx::shaderc AND (NOT DEFINED shaderc_EXECUTABLE OR shaderc_EXECUTABLE))
    set(shaderc "$<TARGET_FILE:bgfx::shaderc>")
  else()
    message(FATAL_ERROR "plum_add_shaders: no shaderc to compile shaders with. Set PLUM_SHADERC to bgfx's shaderc for this machine (PLUM's native package has it).")
  endif()
  # Next to this file in the installed package, else PLUM's source tree.
  set(engine "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/shaders")
  if(NOT EXISTS "${engine}/material.sh")
    get_filename_component(engine "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../plum/render/shaders" ABSOLUTE)
  endif()

  # The API that has the names as written comes first: its messages are the clearest.
  if(EMSCRIPTEN)
    set(profiles 300_es:asm.js)
  elseif(APPLE)
    # Metal is all that runs here; the others show mistakes that only they find.
    set(profiles 430:osx 300_es:osx spirv:linux metal:osx)
  elseif(WIN32)
    set(profiles 430:windows 300_es:windows spirv:linux)
  else()
    set(profiles 430:linux 300_es:linux spirv:linux)
  endif()
  set(shaderc_d3d "")
  if(WIN32 AND NOT arg_DXBC)
    if(PLUM_SHADERC_D3D)
      set(shaderc_d3d "${PLUM_SHADERC_D3D}")
    else()
      set(shaderc_d3d "$ENV{PLUM_SHADERC_D3D}")
    endif()
    if(shaderc_d3d)
      list(APPEND profiles s_5_0:windows)
    else()
      message(STATUS "plum_add_shaders: ${name} not for Direct3D 11 (PLUM_SHADERC_D3D is not set)")
    endif()
  endif()
  list(JOIN profiles "," profiles)

  set(out "${CMAKE_CURRENT_BINARY_DIR}/plum_shaders/${name}")
  set(script "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/PlumCompileShader.cmake")
  set(sources "")
  set(declarations "")
  set(entries "")
  file(GLOB_RECURSE shared CONFIGURE_DEPENDS "${directory}/*.glsl" "${directory}/*.sh")
  file(GLOB_RECURSE files CONFIGURE_DEPENDS RELATIVE "${directory}" "${directory}/*.sc")
  list(SORT files)
  list(LENGTH files count)
  if(count EQUAL 0)
    message(FATAL_ERROR "plum_add_shaders: no .sc files in ${directory}")
  endif()
  foreach(file IN LISTS files)
    # The hash keeps "a-b.sc" and "a_b.sc" apart.
    string(SHA1 hash "${file}")
    string(SUBSTRING "${hash}" 0 8 hash)
    string(MAKE_C_IDENTIFIER "${name}_${file}_${hash}" function)
    string(REGEX REPLACE "\\.sc$" "" material "${file}")
    set(dxbc "")
    if(WIN32 AND arg_DXBC)
      get_filename_component(dxbc "${arg_DXBC}/${file}.bin.h" ABSOLUTE)
    endif()
    add_custom_command(OUTPUT "${out}/${file}.cpp"
      COMMAND "${CMAKE_COMMAND}" "-DSHADERC=${shaderc}" "-DSHADERC_D3D=${shaderc_d3d}" "-DDXBC=${dxbc}" "-DFILE=${directory}/${file}" "-DDIRECTORY=${directory}"
        "-DENGINE=${engine}" "-DBGFX=${BGFX_SHADER_INCLUDE_PATH}" "-DPROFILES=${profiles}" "-DMATERIAL=${material}"
        "-DFUNCTION=${function}" "-DOUT=${out}/${file}" -P "${script}"
      DEPENDS "${directory}/${file}" ${dxbc} ${shared} "${script}" "${engine}/material.sh" "${engine}/material_main.sh"
        "${engine}/clip.sh" "${engine}/color.sh" "${engine}/varying.def.sc"
      COMMENT "Shader ${file}" VERBATIM)
    list(APPEND sources "${out}/${file}.cpp")
    string(APPEND declarations "plum::MaterialShader ${function}();\n")
    string(APPEND entries "      ${function}(),\n")
  endforeach()

  file(CONFIGURE OUTPUT "${out}/include/${name}.hpp" @ONLY CONTENT [[
#pragma once
// Generated by plum_add_shaders (PlumShaders.cmake).
#include <span>

#include "plum/render/material.hpp"

/// The shaders of @directory@, compiled in.
std::span<const plum::MaterialShader> @name@();
]])
  file(CONFIGURE OUTPUT "${out}/${name}.cpp" @ONLY CONTENT [[
// Generated by plum_add_shaders (PlumShaders.cmake).
#include "@name@.hpp"

#include <array>

@declarations@
std::span<const plum::MaterialShader> @name@() {
  static const std::array<plum::MaterialShader, @count@> kShaders{{
@entries@  }};
  return kShaders;
}
]])
  target_sources(${target} PRIVATE "${out}/${name}.cpp" ${sources})
  target_include_directories(${target} PRIVATE "${out}/include")
endfunction()
