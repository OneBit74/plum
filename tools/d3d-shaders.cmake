# SPDX-License-Identifier: MPL-2.0
# The engine's shaders for Direct3D 11 (DXBC, profile s_5_0), compiled ahead into
# plum/render/shaders/dxbc, one header per shader. They are in the repository because only
# Microsoft's compiler makes them; everything else is compiled during the build. Each header
# says which sources it is from, as a hash. cmake -P with ROOT (the repository) and
#   CHECK=ON   fails when a header is missing, left over or from other sources (the unit test
#              `d3d_shaders`; needs no Wine)
#   SHADERC    the shaderc of `nix build .#shaderc-d3d`, with BGFX, its shader includes, and
#              WORK_DIR for files made on the way: compiles what CHECK would complain about
# tools/d3d-shaders.sh calls it with these.
cmake_minimum_required(VERSION 3.28)

get_filename_component(ROOT "${ROOT}" ABSOLUTE)
set(engine "${ROOT}/plum/render/shaders")
set(output "${engine}/dxbc")
# No --Werror: the compiler takes returns out of a loop for uninitialized values.
set(options --platform windows --profile s_5_0 -O 3)
set(material_compiler "${ROOT}/cmake/PlumCompileShader.cmake")

# Another bgfx may bring another shaderc, compiler DLL and binary format.
file(READ "${ROOT}/flake.lock" lock)
string(JSON bgfx_revision GET "${lock}" nodes bgfx-src locked rev)

# What <file> is made of: it and the engine's files it includes, those of the files too.
function(collect_sources file result)
  set(found "${${result}}")
  if(NOT file IN_LIST found)
    list(APPEND found "${file}")
    file(STRINGS "${file}" includes REGEX "^#include \"")
    foreach(line IN LISTS includes)
      string(REGEX REPLACE "^#include \"([^\"]*)\".*" "\\1" name "${line}")
      collect_sources("${engine}/${name}" found)
    endforeach()
  endif()
  set(${result} "${found}" PARENT_SCOPE)
endfunction()

function(is_material shader result)
  get_filename_component(directory "${shader}" DIRECTORY)
  set(${result} OFF PARENT_SCOPE)
  if(directory STREQUAL "${engine}/materials")
    set(${result} ON PARENT_SCOPE)
  endif()
endfunction()

# The same on every machine: names are relative to the repository, and a checkout with Windows'
# line endings counts as one without.
function(hash_sources shader result)
  set(sources "${engine}/varying.def.sc")
  collect_sources("${shader}" sources)
  is_material("${shader}" material)
  if(material)
    # The wrapping is in the script.
    collect_sources("${engine}/material.sh" sources)
    collect_sources("${engine}/material_main.sh" sources)
    list(APPEND sources "${material_compiler}")
  endif()
  set(all "bgfx ${bgfx_revision}\n${options}\n")
  foreach(source IN LISTS sources)
    file(READ "${source}" text)
    string(REPLACE "\r\n" "\n" text "${text}")
    string(SHA256 hash "${text}")
    file(RELATIVE_PATH name "${ROOT}" "${source}")
    string(APPEND all "${hash} ${name}\n")
  endforeach()
  string(SHA256 hash "${all}")
  set(${result} "${hash}" PARENT_SCOPE)
endfunction()

function(run)
  execute_process(COMMAND ${ARGN} RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE log)
  if(NOT result EQUAL 0)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E echo "${log}")
    message(FATAL_ERROR "${shader} does not compile, see above")
  endif()
endfunction()

file(GLOB shaders "${engine}/vs_*.sc" "${engine}/fs_*.sc" "${engine}/materials/*.sc")
list(LENGTH shaders count)
if(count LESS 10)
  message(FATAL_ERROR "only ${count} shaders found in ${engine}")
endif()
file(GLOB left_over "${output}/*.h")

set(outdated "")
foreach(shader IN LISTS shaders)
  get_filename_component(name "${shader}" NAME_WE)
  set(header "${output}/${name}.sc.bin.h")
  list(REMOVE_ITEM left_over "${header}")
  hash_sources("${shader}" hash)
  set(old "")
  if(EXISTS "${header}")
    file(READ "${header}" old LIMIT 600)
  endif()
  string(FIND "${old}" "// Sources: ${hash}" at)
  if(NOT at EQUAL -1)
    continue()
  endif()
  if(CHECK)
    string(APPEND outdated "  ${name}.sc\n")
    continue()
  endif()

  message(STATUS "${name}.sc")
  set(compiled "${WORK_DIR}/${name}.sc")
  file(MAKE_DIRECTORY "${WORK_DIR}")
  is_material("${shader}" material)
  if(material)
    run("${CMAKE_COMMAND}" "-DSHADERC_D3D=${SHADERC}" "-DFILE=${shader}" "-DDIRECTORY=${engine}/materials"
      "-DENGINE=${engine}" "-DBGFX=${BGFX}" -DPROFILES=s_5_0:windows "-DMATERIAL=${name}" -DFUNCTION=unused
      "-DOUT=${compiled}" -P "${material_compiler}")
  else()
    set(type vertex)
    if(name MATCHES "^fs_")
      set(type fragment)
    endif()
    run("${SHADERC}" -f "${shader}" -o "${compiled}.dxbc.h" --bin2c shader -i "${engine}" -i "${BGFX}"
      --varyingdef "${engine}/varying.def.sc" --type ${type} ${options})
  endif()
  # The bytes alone, as decimal numbers: shorter than bin2c's text.
  file(READ "${compiled}.dxbc.h" text)
  string(REGEX REPLACE "//[^\n]*" "" text "${text}")
  string(REGEX MATCHALL "0x[0-9a-fA-F][0-9a-fA-F]" bytes "${text}")
  list(LENGTH bytes size)
  if(size LESS 100)
    message(FATAL_ERROR "${shader}: no shader in ${compiled}.dxbc.h")
  endif()
  list(TRANSFORM bytes APPEND ",")
  string(JOIN "" text ${bytes})
  foreach(byte RANGE 255)
    math(EXPR hex "${byte}" OUTPUT_FORMAT HEXADECIMAL)
    string(REGEX REPLACE "^0x(.)$" "0x0\\1" hex "${hex}")
    string(REPLACE "${hex}," "${byte}," text "${text}")
  endforeach()
  string(REGEX REPLACE "(([0-9]+,)([0-9]+,)([0-9]+,)([0-9]+,)([0-9]+,)([0-9]+,)([0-9]+,)([0-9]+,))" "\\1 " text "${text}")
  string(REGEX REPLACE "([^ ]+ [^ ]+ [^ ]+ [^ ]+) " "\\1\n" text "${text}")
  string(REPLACE " " "" text "${text}")
  file(STRINGS "${shader}" license REGEX "SPDX-License-Identifier: ")
  file(WRITE "${header}" "\
${license}
// Generated by tools/d3d-shaders.sh from ${name}.sc for Direct3D 11.
// Sources: ${hash}
#include <cstdint>

static const std::uint8_t ${name}_dxbc[${size}] = {
${text}};
")
endforeach()

foreach(file IN LISTS left_over)
  if(CHECK)
    file(RELATIVE_PATH name "${ROOT}" "${file}")
    string(APPEND outdated "  ${name}: of no shader\n")
  else()
    file(REMOVE "${file}")
  endif()
endforeach()
if(outdated)
  message(FATAL_ERROR "the Direct3D shaders in plum/render/shaders/dxbc are not those of the current sources; run tools/d3d-shaders.sh:\n${outdated}")
endif()
message(STATUS "${count} Direct3D shaders are up to date")
